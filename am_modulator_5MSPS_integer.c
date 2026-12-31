// Kompilieren: gcc -O3 -march=native am_modulator_5MSPS_integer.c -o am_modulator_5MSPS -lpthread -lm
// Aufruf: ./am_modulator_5MSPS 1234:603000 1235:828000
// C-QUAM Stereo: Kanal als port:freq:q angeben, z.B. 1235:828000:q
//   (q-Kanaele erwarten interleaved u8 Stereo L/R, 25 kSPS pro Kanal: ffmpeg ... -f u8 -ar 25000 -ac 2)
// sudo fl2k_tcp -a 127.0.0.1 -p 12345 -s 10000000

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <math.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>
#include <string.h>
#include <getopt.h> // Für Befehlszeilenparameter
#include <strings.h>
#include <time.h>
#include <errno.h>

#define INTER_RATE   5000000.0f 
#define RING_SIZE    1048576
#define AUDIO_CHUNK  500  
#define UPSAMPLE_FAC 200     // 5.0 MHz / 25 kHz Audio Rate
#define LUT_BITS     12      // 12-Bit LUT = 4096 Einträge
#define LUT_SIZE     (1 << LUT_BITS)

// --- C-QUAM (Motorola) ---
// I = 1 + m*(L+R)/2 (Hüllkurve, mono-kompatibel), Q = m*(L-R)/2 + Pilot
// Sendesignal: I * cos(wt + atan2(Q, I))
#define MOD_INDEX      0.5f   // Modulationsgrad bei Vollaussteuerung (wie AM-Kanäle)
#define PILOT_DEPTH    0.05f  // 25 Hz Stereo-Pilot, 5 % (Q-Kanal)
#define PILOT_HZ       25.0
#define AUDIO_RATE_HZ  25000.0
#define PILOT_INC      ((uint32_t)(4294967296.0 * PILOT_HZ / AUDIO_RATE_HZ))

// --- SOFTWARE-PACING (RAW HF Ausgabe), Schwellen wie im DspWorker ---
// Der Modulator rechnet schneller als Echtzeit. Ohne Bremse laeuft er los, bis alle
// Puffer (Kernel, Netzwerk, Empfaenger) voll sind, und haengt dann in send().
// Deshalb darf er der Uhr nur um einen begrenzten Vorlauf ("Lead") voraus sein.
#define TARGET_LEAD_US  80000.0   // gewuenschter Vorlauf: 80 ms
#define MAX_LEAD_US     150000.0  // ab hier wird gebremst: 150 ms

static double monotonic_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e6 + ts.tv_nsec / 1e3;
}

static void sleep_us(double us) {
    struct timespec req;
    req.tv_sec  = (time_t)(us / 1e6);
    req.tv_nsec = (long)((us - req.tv_sec * 1e6) * 1e3);
    while (nanosleep(&req, &req) == -1 && errno == EINTR) { }
}

// Globale NCO Sinus-Tabelle
int16_t sine_lut[LUT_SIZE];

typedef struct {
    int sock;
    uint8_t ring[RING_SIZE];
    volatile uint32_t head, tail;
    
    // NCO Parameter (32-Bit Phasenakkumulator)
    uint32_t phase;
    uint32_t phase_inc;
    
    // Modulations-Register
    int32_t mod_register;
    int32_t audio_buf[AUDIO_CHUNK];
    
    // Gain & AGC (Bleibt float, da nur in der langsamen Schleife berechnet)
    float last_min_in, last_max_in;
    float gain;          
    float peak_hold;
    float freq;
    float external_gain;
    int32_t total_gain_int; 
    int32_t carrier_base_int;
    
    int port;

    // C-QUAM
    int cquam;                        // 0 = AM, 1 = C-QUAM Stereo
    int32_t audio_buf_r[AUDIO_CHUNK]; // rechter Kanal (audio_buf = links)
    uint32_t pilot_phase;             // 25 Hz Pilot-Phasenakkumulator
    uint32_t phi;                     // aktuelle C-QUAM Phasenablage (Q32)
} Channel;

// --- SFERICS / BLITZ SIMULATION GLOBALS ---
// Volatile für lock-freien Transfer zwischen UDP-Thread und RF-Loop
volatile int32_t  sferics_trigger_amp = 0;   // Amplitude des Blitzes
volatile int32_t  sferics_trigger_decay = 0; // Q30 Faktor für den Abfall (Hüllkurve; Q15 hätte die Dauer an die NCO-Rate gekoppelt, s.u.)

// Struktur für den Sferics-Control-Thread
typedef struct {
    uint32_t inter_rate; // Wird benötigt, um die ms in Samples umzurechnen
} SfericsControlData;

// --- BREITBAND-RAUSCHTEPPICH (Noise Floor) ---
// Steuerung per UDP (Port 8890): "<snr_db>[:<bw_khz>]" oder "off"
//   snr_db : Traeger/Rausch-Abstand eines unmodulierten Traegers (Referenz-Amplitude
//            16384 vor der DAC-Skalierung) in der Bezugsbandbreite bw_khz (Default 9 kHz).
// Volatile fuer lock-freien Transfer zwischen UDP-Thread und RF-Loop.
#define NOISE_PORT      8890
#define NOISE_REF_AMP   16384.0f   // Amplitude eines Traegers (carrier_base_int bei Ext-Gain 1.0)
#define NOISE_G_SIGMA   147.8f     // Sigma der Summe aus 4 Zufallsbytes (minus 510)
volatile int32_t noise_gain_q8   = 0;       // 0 = Rauschen aus; sonst Skalierung (Q8)
volatile float   noise_snr_shown = 1000.0f; // nur fuer die Konsolenanzeige

// Spektrale Neigung (optional): Man-made-Noise faellt nach ITU-R P.372 mit Fam = c - d*log10(f),
// d = 27,7 (Leistungsdichte ~ f^-2,77). Naeherung: zwei Ein-Pol-Tiefpaesse (Q16-Koeffizienten),
// Eckfrequenzen 150 kHz / 400 kHz (Abweichung von der Geraden ca. 0,6-2,2 dB rms je nach NCO-Rate,
// unterhalb 150 kHz flach). Der SNR-Wert gilt dann bei NOISE_TILT_REF_HZ (P.372-Werte sind bei 1 MHz
// angegeben); das Rauschen ist bei tieferen Frequenzen staerker, bei hoeheren schwaecher.
#define NOISE_TILT_FC1_HZ  150000.0
#define NOISE_TILT_FC2_HZ  400000.0
#define NOISE_TILT_REF_HZ  1000000.0
volatile int32_t noise_tilt_on   = 0;       // 0 = weiss, 1 = P.372-Neigung
volatile int32_t noise_a1_q16    = 65536;   // Koeffizient Tiefpass 1 (Q16)
volatile int32_t noise_a2_q16    = 65536;   // Koeffizient Tiefpass 2 (Q16)
volatile int32_t noise_tilt_shown = 0;      // nur fuer die Konsolenanzeige

// |H(f)|^2 eines digitalen Ein-Pol-Tiefpasses y += a*(x-y)
static double onepole_h2(double a, double f, double fs) {
    double b = 1.0 - a, w = 2.0 * M_PI * f / fs;
    return (a * a) / (1.0 + b * b - 2.0 * b * cos(w));
}

static void noise_set(float snr_db, float bw_khz, uint32_t inter_rate, int tilt) {
    if (snr_db >= 100.0f) { noise_gain_q8 = 0; noise_snr_shown = 1000.0f; return; }
    if (snr_db < -20.0f) snr_db = -20.0f;
    if (bw_khz < 0.1f) bw_khz = 0.1f;
    // Weisses Rauschen ueber fs/2: sigma_ges = sigma_bw * sqrt((fs/2) / bw)
    double sigma_bw  = (NOISE_REF_AMP / 1.41421356) / pow(10.0, snr_db / 20.0);
    double sigma_tot = sigma_bw * sqrt((inter_rate * 0.5) / (bw_khz * 1000.0));
    double g = sigma_tot / NOISE_G_SIGMA * 256.0;

    if (tilt) {
        // Koeffizienten (auf Q16 gerundet, damit Normierung und Filter exakt zusammenpassen)
        int32_t a1q = (int32_t)lround((1.0 - exp(-2.0 * M_PI * NOISE_TILT_FC1_HZ / inter_rate)) * 65536.0);
        int32_t a2q = (int32_t)lround((1.0 - exp(-2.0 * M_PI * NOISE_TILT_FC2_HZ / inter_rate)) * 65536.0);
        if (a1q < 1) a1q = 1;
        if (a1q > 65536) a1q = 65536;
        if (a2q < 1) a2q = 1;
        if (a2q > 65536) a2q = 65536;
        // Normierung: Leistungsdichte bei NOISE_TILT_REF_HZ == Leistungsdichte des weissen Modells
        double h2 = onepole_h2(a1q / 65536.0, NOISE_TILT_REF_HZ, inter_rate)
                  * onepole_h2(a2q / 65536.0, NOISE_TILT_REF_HZ, inter_rate);
        g /= sqrt(h2);
        noise_a1_q16 = a1q;
        noise_a2_q16 = a2q;
    }

    noise_tilt_shown = tilt ? 1 : 0;
    noise_tilt_on = tilt ? 1 : 0;

    if (g > 16777215.0) g = 16777215.0;
    if (g < 1.0) g = 1.0;
    noise_snr_shown = snr_db;
    noise_gain_q8 = (int32_t)g;
}

// Thread fuer den Rauschgenerator (Port 8890)
void* noise_receiver(void* arg) {
    SfericsControlData *scd = (SfericsControlData*)arg;
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in addr = { .sin_family=AF_INET, .sin_port=htons(NOISE_PORT), .sin_addr.s_addr=INADDR_ANY };
    bind(sock, (struct sockaddr *)&addr, sizeof(addr));

    char buf[256];
    while(1) {
        ssize_t n = recv(sock, buf, sizeof(buf)-1, 0);
        if (n > 0) {
            buf[n] = '\0';
            if (strncasecmp(buf, "off", 3) == 0) {
                noise_set(100.0f, 9.0f, scd->inter_rate, 0);
            } else {
                float snr = 0.0f, bw = 9.0f, tilt = 0.0f;
                int cnt = sscanf(buf, "%f:%f:%f", &snr, &bw, &tilt);
                // ohne 3. Feld: weisses Rauschen (rueckwaertskompatibel)
                if (cnt >= 1) noise_set(snr, (cnt >= 2) ? bw : 9.0f, scd->inter_rate, (cnt >= 3 && tilt > 0.5f) ? 1 : 0);
            }
        }
    }
    return NULL;
}


// Thread für Audiosignale (UDP)
void* audio_receiver(void* arg) {
    Channel *ch = (Channel*)arg;
    uint8_t buf[4096];
    while(1) {
        ssize_t n = recv(ch->sock, buf, sizeof(buf), 0);
        if (n > 0) {
            for (int i = 0; i < n; i++) {
                ch->ring[ch->head & (RING_SIZE - 1)] = buf[i];
                ch->head++;
            }
        } else { usleep(100); }
    }
    return NULL;
}

// Thread für die Steuersignale (Port 8888)
typedef struct { Channel *channels; int num_transmitters; } ControlData;

void* control_receiver(void* arg) {
    ControlData *cd = (ControlData*)arg;
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in addr = { .sin_family=AF_INET, .sin_port=htons(8888), .sin_addr.s_addr=INADDR_ANY };
    bind(sock, (struct sockaddr *)&addr, sizeof(addr));
    
    char buf[256];
    while(1) {
        ssize_t n = recv(sock, buf, sizeof(buf)-1, 0);
        if (n > 0) {
            buf[n] = '\0';
            float f_val, g_val;
            if (sscanf(buf, "%f:%f", &f_val, &g_val) == 2) {
                // Suche den passenden Kanal anhand der Frequenz
                for (int i = 0; i < cd->num_transmitters; i++) {
                    if (fabsf(cd->channels[i].freq - f_val) < 1.0f) {
                        cd->channels[i].external_gain = g_val;
                        break;
                    }
                }
            }
        }
    }
    return NULL;
}

// Thread für die Sferics (Port 8889)
void* sferics_receiver(void* arg) {
    SfericsControlData *scd = (SfericsControlData*)arg;
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in addr = { .sin_family=AF_INET, .sin_port=htons(8889), .sin_addr.s_addr=INADDR_ANY };
    bind(sock, (struct sockaddr *)&addr, sizeof(addr));
    
    char buf[256];
    while(1) {
        ssize_t n = recv(sock, buf, sizeof(buf)-1, 0);
        if (n > 0) {
            buf[n] = '\0';
            float amp_val, decay_ms;
            // Format: Amplitude : Dauer in ms (z.B. "800:12.5")
            if (sscanf(buf, "%f:%f", &amp_val, &decay_ms) == 2) {
                // Berechne, wie viele Samples der Blitz dauert
                if (decay_ms < 0.1f) decay_ms = 0.1f;
                float total_samples = (decay_ms / 1000.0f) * scd->inter_rate;
                
                // Berechne den Decay-Faktor, sodass das Signal nach 'total_samples' auf 1% abfällt.
                // Formel: e^( ln(0.01) / total_samples )
                double decay_factor = exp(-4.60517 / ((double)total_samples + 1.0));
                
                // Wandle in Q30 Fixed-Point. Hintergrund: In Q15 ist 32767/32768 der groesste Faktor < 1, die
                // Huellkurve fiele dann linear um 1 LSB/Sample und endete nach spaetestens 32767 Samples. Die
                // maximale Burstdauer haenge damit an der NCO-Rate (6,5 ms @ 5 MHz, 13 ms @ 2,5 MHz, 2,6 ms @ 12,5 MHz,
                // 1,3 ms @ 25 MHz) und decay_ms wirkte darueber nicht mehr. Fuer einen einzelnen Stroke sind ein paar ms
                // ohnehin realistisch; mit Q30 gilt der angeforderte Wert dagegen unabhaengig von der Samplerate.
                int32_t decay_q30 = (int32_t)(decay_factor * 1073741824.0);
                if (decay_q30 > 1073741823) decay_q30 = 1073741823;
                
                // Übergib die Werte an die RF-Schleife (Trigger setzen)
                sferics_trigger_decay = decay_q30;
                __atomic_thread_fence(__ATOMIC_RELEASE); // decay muss vor amp ("Go") sichtbar sein (ARM)
                if (amp_val > 60000.0f) amp_val = 60000.0f; // Overflow-Schutz im RF-Loop
                sferics_trigger_amp = (int32_t)amp_val; // Schreibt zuletzt, dient als "Go"-Signal
            }
        }
    }
    return NULL;
}

static inline void track_level(float f, float *peak, float *mn, float *mx) {
    if (fabsf(f) > *peak) *peak = fabsf(f);
    if (f < *mn) *mn = f;
    if (f > *mx) *mx = f;
}

int main(int argc, char *argv[]) {
    int bit_depth = 8;
    float init_noise_snr = 1000.0f; // -n <snr_db>: Rauschteppich beim Start (Default: aus)
    int init_noise_tilt = 0;        // -T: P.372-Neigung beim Start (Default: weiss)
    float sample_rate_msps = 10.0f;
    int dac_unsigned = 0;           // -U: Offset-Binaer statt Zweierkomplement
    int pacing = 1;                 // -P schaltet das Software-Pacing ab
    
    int opt;
    while ((opt = getopt(argc, argv, "b:s:n:TPU")) != -1) {
        switch (opt) {
            case 'b': bit_depth = atoi(optarg); break;
            case 's': sample_rate_msps = atof(optarg); break;
            case 'n': init_noise_snr = atof(optarg); break;
            case 'T': init_noise_tilt = 1; break;
            case 'P': pacing = 0; break;
            case 'U': dac_unsigned = 1; break;
            default:
                fprintf(stderr, "Nutzung: %s [-b bits] [-s msps] [-n snr_db] [-T] [-P] [-U] <port1:freq1> ...\n", argv[0]);
                return 1;
        }
    }

    if (optind >= argc) {
        fprintf(stderr, "Nutzung: %s [-b bits] [-s msps] [-n snr_db] [-T] [-P] [-U] <port1:freq1> <port2:freq2> ...\n", argv[0]);
        fprintf(stderr, "Optionen:\n");
        fprintf(stderr, "  -b <bits> : 8 (Default), 10, 12, 14, 16 Bit Skalierung\n");
        fprintf(stderr, "  -s <msps> : Ausgangs-Samplerate in MSPS (5, 10 (Default), 12.5, 25)\n");
        fprintf(stderr, "  -n <dB>   : Rauschteppich beim Start (SNR eines Traegers in 9 kHz); Laufzeit-Steuerung per UDP Port 8890\n");
        fprintf(stderr, "  -T        : Rauschteppich mit P.372-Neigung (SNR gilt bei 1 MHz, tiefer mehr Rauschen) statt weiss\n");
        fprintf(stderr, "  -P        : Software-Pacing abschalten (Takt dann allein durch den TCP-Rueckstau des Empfaengers)\n");
        fprintf(stderr, "  -U        : unsigned Ausgabe (Offset-Binaer, Mitte = 2^(bits-1)) fuer R2R-DACs; nicht fuer fl2k_tcp\n");
        fprintf(stderr, "Kanalformat: port:freq[:q]  (q = C-QUAM Stereo, Eingang u8 interleaved L/R, 25 kSPS)\n");
        fprintf(stderr, "Beispiele:\n");
        fprintf(stderr, "  Default : %s 1234:603000 1235:828000\n", argv[0]);
        fprintf(stderr, "  C-QUAM  : %s 1234:603000 1235:828000:q\n", argv[0]);
        fprintf(stderr, "  Erweitert: %s -b 16 -s 12.5 1234:603000 1235:828000\n", argv[0]);
        return 1;
    }

    // 1. Initialisiere die NCO Lookup-Tabelle (einmalig beim Start)
    for(int i = 0; i < LUT_SIZE; i++) {
        sine_lut[i] = (int16_t)(round(sin(2.0 * M_PI * i / LUT_SIZE) * 32767.0));
    }

    int num_transmitters = argc - optind;
    Channel *channels = calloc(num_transmitters, sizeof(Channel));
    if (!channels) { perror("calloc"); return 1; }

    // Raten und Upsampling berechnen (Rückwärtskompatibilität gewährleisten)
    uint32_t current_inter_rate;
    uint32_t current_upsample;
    int out_multiplier;

    if (sample_rate_msps == 10.0f) {
        // Exaktes Original-Verhalten: 5 MSPS NCO Rate, Upsampling 200, Faktor 2 Verdopplung am Ausgang
        current_inter_rate = (uint32_t)INTER_RATE;
        current_upsample = UPSAMPLE_FAC;
        out_multiplier = 2;
    } else {
        // Direkte NCO-Taktung auf Ziel-Samplerate (5, 12.5, 25)
        current_inter_rate = (uint32_t)(sample_rate_msps * 1000000.0f);
        current_upsample = current_inter_rate / 25000; // e.g. 12.5M / 25k = 500
        out_multiplier = 1;
    }

    if (init_noise_snr < 100.0f) noise_set(init_noise_snr, 9.0f, current_inter_rate, init_noise_tilt);

    for (int i = 0; i < num_transmitters; i++) {
        // Parsing "Port:Frequenz"
        char *arg_copy = strdup(argv[optind + i]);
        char *p_str = strtok(arg_copy, ":");
        char *f_str = strtok(NULL, ":");
        
        channels[i].port = atoi(p_str);
        channels[i].freq = atof(f_str);
        char *m_str = strtok(NULL, ":");
        channels[i].cquam = (m_str && (m_str[0]=='q' || m_str[0]=='Q' || m_str[0]=='c' || m_str[0]=='C' || m_str[0]=='s' || m_str[0]=='S')) ? 1 : 0;
        channels[i].external_gain = 1.0f;
        free(arg_copy);

        // Socket Setup
        channels[i].sock = socket(AF_INET, SOCK_DGRAM, 0);
        struct sockaddr_in addr = { .sin_family=AF_INET, .sin_port=htons(channels[i].port), .sin_addr.s_addr=INADDR_ANY };
        bind(channels[i].sock, (struct sockaddr *)&addr, sizeof(addr));
        fcntl(channels[i].sock, O_NONBLOCK);
        
        channels[i].gain = 1.0f;
        channels[i].peak_hold = 0.1f;
        
        // NCO Phase Increment basierend auf dynamischer NCO Clock (current_inter_rate)
        double fraction = channels[i].freq / (double)current_inter_rate;
        channels[i].phase_inc = (uint32_t)(fraction * 4294967296.0);
        channels[i].phase = 0;

        pthread_t tid;
        pthread_create(&tid, NULL, audio_receiver, &channels[i]);
    }

    // Starte den Control-Receiver
    ControlData cd = { channels, num_transmitters };
    pthread_t ctid;
    pthread_create(&ctid, NULL, control_receiver, &cd);

    // --- NEU: Starte den Sferics/Blitz-Receiver ---
    SfericsControlData *scd = malloc(sizeof(SfericsControlData));
    scd->inter_rate = current_inter_rate;
    pthread_t stid;
    pthread_create(&stid, NULL, sferics_receiver, scd);

    // Rauschteppich-Receiver (UDP Port 8890)
    pthread_t ntid;
    pthread_create(&ntid, NULL, noise_receiver, scd);

    // TCP Setup für fl2k_tcp 
    int listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    int opt_sock = 1; setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt_sock, sizeof(opt_sock));
    struct sockaddr_in s_addr = { .sin_family=AF_INET, .sin_port=htons(12345), .sin_addr.s_addr=INADDR_ANY };
    bind(listen_fd, (struct sockaddr *)&s_addr, sizeof(s_addr));
    listen(listen_fd, 1);
    
    printf("Warte auf SDR (%g MSPS, %d Bit) an Port 12345...\n", sample_rate_msps, bit_depth);
    int client_fd = accept(listen_fd, NULL, NULL);

    // Dynamische Puffergröße um auch 25 MSPS (1000er Upsample) bei 16 Bit zu puffern.
    // Maximal benötigte Samples: Audio-Chunk (500) * Upsample (max 1000) * Multiplikator (2)
    // = 1.000.000 Samples. * 2 Byte bei 16-Bit = 2 Megabyte
    size_t dac_max_samples = AUDIO_CHUNK * 1000 * 2;
    uint8_t *dac_out = malloc(dac_max_samples * 2); 
    
    int debug_counter = 0;

    // Wird erst nach der Begrenzung addiert: -2^(n-1)..2^(n-1)-1 -> 0..2^n-1
    const int32_t dac_offset = dac_unsigned ? (1 << (bit_depth - 8 + 7)) : 0;

    // Pacing: Echtzeit-Referenz ist die tatsaechliche Ausgabe-Samplerate
    const double out_rate = (double)current_inter_rate * out_multiplier;
    const double pace_start_us = monotonic_us();   // erst ab Verbindungsaufbau
    double cumulative_realtime_us = 0.0;
    
    // Skalierungsfaktor für den DAC. Verhindert Übersteuerung bei der Summierung.
    // Ein höherer Wert macht das Gesamtsignal leiser.
    int32_t dac_divisor = 230 * num_transmitters; 
    
    // Hard-Limiter Grenzen dynamisch nach Bittiefe berechnen
    int32_t max_val = (1 << (bit_depth - 1)) - 1;
    int32_t min_val = -(1 << (bit_depth - 1));

    // Sferics-State: MUSS ueber Chunk-Grenzen erhalten bleiben (sonst werden Blitze nach
    // max. 20 ms abgeschnitten und der PRNG liefert in jedem Chunk dieselbe Folge).
    int32_t sferics_env = 0;   // Aktuelle Hüllkurve (Q30)
    int32_t sferics_amp = 0;   // Gescannte Amplitude
    int32_t sferics_decay = 0; // Abklingfaktor (Q30)
    uint32_t sferics_prng = 2463534242u; // Seed für den Xorshift RNG
    uint32_t noise_prng   = 0x9E3779B9u; // eigener PRNG für den Rauschteppich
    int64_t  noise_s1 = 0, noise_s2 = 0;  // Zustaende der beiden Neigungs-Tiefpaesse (Q8)

    while(1) {
        // ====================================================================
        // LANGSAME SCHLEIFE (AUDIO RATE)
        // ====================================================================
        for (int i = 0; i < num_transmitters; i++) {
            // Wir setzen die Werte NICHT mehr hart auf 0, 
            // sondern nur, wenn wir Daten haben.
            float current_chunk_peak = 0.0f; 
            int data_present = 0;

            // C-QUAM Kanäle liefern interleaved L/R (2 Bytes pro Audio-Sample)
            uint32_t need = channels[i].cquam ? 2 * AUDIO_CHUNK : AUDIO_CHUNK;
            if ((channels[i].head - channels[i].tail) >= need) {
                data_present = 1;
                // Lokale Min/Max für diesen EINEN Block
                float block_min = 0.0f;
                float block_max = 0.0f;

                for (int j = 0; j < AUDIO_CHUNK; j++) {
                    // Wandle 8-Bit unsigned auf signed int32_t (-128 bis 127)
                    int32_t raw_val = (int32_t)channels[i].ring[channels[i].tail++ & (RING_SIZE - 1)] - 128;
                    channels[i].audio_buf[j] = raw_val;
                    track_level((float)raw_val / 128.0f, &current_chunk_peak, &block_min, &block_max);
                    if (channels[i].cquam) {
                        int32_t raw_r = (int32_t)channels[i].ring[channels[i].tail++ & (RING_SIZE - 1)] - 128;
                        channels[i].audio_buf_r[j] = raw_r;
                        track_level((float)raw_r / 128.0f, &current_chunk_peak, &block_min, &block_max);
                    }
                }
                // Nur bei echten Daten die "Anzeige-Variablen" aktualisieren
                channels[i].last_min_in = block_min;
                channels[i].last_max_in = block_max;
            } else {
                memset(channels[i].audio_buf, 0, sizeof(channels[i].audio_buf));
                memset(channels[i].audio_buf_r, 0, sizeof(channels[i].audio_buf_r));
            }

            // AGC nur nachführen, wenn Daten da waren oder das Signal zu laut war
            // Das verhindert das "Hochlaufen" des Gains in Pausen (Gating)
            if (data_present || current_chunk_peak > channels[i].peak_hold) {
                channels[i].peak_hold = 0.995f * channels[i].peak_hold + 0.005f * current_chunk_peak;
                float target_gain = 0.8f / (channels[i].peak_hold + 0.001f);
                channels[i].gain = 0.998f * channels[i].gain + 0.002f * target_gain;
                if (channels[i].gain > 8.0f) channels[i].gain = 8.0f; 
                if (channels[i].gain < 0.1f) channels[i].gain = 0.1f;
            }

            // Gain für Integer-Mathe vorberechnen (Mod-Index 0.5 aus deinem Code entspricht Faktor 64.0f)
            channels[i].total_gain_int = (int32_t)(channels[i].gain * channels[i].external_gain * 64.0f);
            channels[i].carrier_base_int = (int32_t)(16384.0f * channels[i].external_gain);
        }

        // Rauschgenerator-Gain einmal pro Chunk (20 ms) aus dem volatile-Wert uebernehmen
        const int32_t noise_gain = noise_gain_q8;
        const int32_t noise_tilt = noise_tilt_on;
        const int64_t noise_a1 = noise_a1_q16, noise_a2 = noise_a2_q16;

        // ====================================================================
        // SCHNELLE SCHLEIFE (RF RATE) - Sample & Hold Architektur
        // ====================================================================
        unsigned int out_idx = 0; // Index zählt jetzt in Samples (nicht zwingend in Bytes)
        int32_t dac_min_int = 32767, dac_max_int = -32768;
        
        for (int a = 0; a < AUDIO_CHUNK; a++) {
            
            // Modulationsregister updaten
            for (int i = 0; i < num_transmitters; i++) {
                // Träger-Basisamplitude + moduliertes Signal
                if (channels[i].cquam) {
                    // C-QUAM: Hüllkurve I = 1+L+R (mono-kompatibel), Phase = atan2(Q, I)
                    float l = (float)channels[i].audio_buf[a]   / 128.0f;
                    float r = (float)channels[i].audio_buf_r[a] / 128.0f;
                    float sum  = 0.5f * (l + r);
                    float diff = 0.5f * (l - r);
                    // 25 Hz Pilotton (5 %) im Q-Kanal, Phase läuft auch bei Audio-Pausen durch
                    float pilot = PILOT_DEPTH * (float)sine_lut[channels[i].pilot_phase >> (32 - LUT_BITS)] / 32767.0f;
                    channels[i].pilot_phase += PILOT_INC;
                    float gi = MOD_INDEX * channels[i].gain;
                    float I = 1.0f + gi * sum;
                    float Q = gi * diff + pilot;
                    channels[i].mod_register = (int32_t)((float)channels[i].carrier_base_int * I);
                    // Phase in Q32: +-pi <-> +-2^31 (|phi| < pi/2 da I >= 0.3)
                    channels[i].phi = (uint32_t)(int32_t)(atan2f(Q, I) * (2147483648.0f / (float)M_PI));
                } else {
                    channels[i].mod_register = channels[i].carrier_base_int + (channels[i].audio_buf[a] * channels[i].total_gain_int);
                    channels[i].phi = 0;
                }
            }

            // 2. Das Modulationsregister für den Upsampling-Faktor halten
            for (int u = 0; u < current_upsample; u++) {
                int32_t mix = 0;
                
                for (int i = 0; i < num_transmitters; i++) {
                    // NCO Schritt
                    channels[i].phase += channels[i].phase_inc;
                    
                    // Träger aus LUT holen
                    int32_t carrier = sine_lut[(channels[i].phase + channels[i].phi) >> (32 - LUT_BITS)];
                    
                    // Amplituden-Modulation: Träger * (Basis + Audio)
                    // int64_t Cast verhindert Überlauf bei sehr hohem Gain, Shift >> 15 skaliert zurück
                    int32_t modulated = (int32_t)(((int64_t)channels[i].mod_register * carrier) >> 15);
                    
                    mix += modulated;
                }
                
                // ==========================================================
                // --- SFERICS INJECTION (Direkt im HF-Summensignal) ---
                // ==========================================================
                // 1. Prüfen, ob ein neuer Blitz vom UDP-Thread ankam
                if (sferics_trigger_amp > 0) {
                    __atomic_thread_fence(__ATOMIC_ACQUIRE);
                    sferics_amp = sferics_trigger_amp;
                    sferics_decay = sferics_trigger_decay;
                    sferics_env = 1073741823;  // Starte Hüllkurve bei 1.0 (Q30 max)
                    sferics_trigger_amp = 0; // Acknowledge (Clear trigger)
                }

                // 2. Blitz berechnen (nur wenn die Hüllkurve aktiv ist)
                if (sferics_env > 0) {
                    // Extrem schneller Xorshift32 PRNG (ersetzt langsames rand())
                    sferics_prng ^= sferics_prng << 13;
                    sferics_prng ^= sferics_prng >> 17;
                    sferics_prng ^= sferics_prng << 5;
                    
                    // Rauschen generieren (-32768 bis +32767)
                    int32_t noise = (int32_t)(sferics_prng & 0xFFFF) - 32768;
                    
                    // Amplitude mit Hüllkurve (Q30 -> Q15 fuer die Multiplikation) modulieren und skalieren
                    // (noise * env) >> 15 hält das Signal im int16 Bereich, danach mit Amp multiplizieren
                    int32_t burst = (((noise * (sferics_env >> 15)) >> 15) * sferics_amp) >> 8; 
                    
                    mix += burst; // Zum RF Summensignal hinzufügen
                    
                    // Hüllkurve für das nächste Sample abfallen lassen (Q30 Multiplikation)
                    sferics_env = (int32_t)(((int64_t)sferics_env * sferics_decay) >> 30);
                    
                    // Hard-Cutoff um Rechenzeit zu sparen, wenn der Blitz "vorbei" ist
                    if (sferics_env < 327680) sferics_env = 0; // ~0.03 % wie zuvor (10/32768) 
                }
                // ==========================================================

                // ==========================================================
                // --- RAUSCHTEPPICH (Gauss-Naeherung, weiss ueber 0..fs/2) ---
                // ==========================================================
                // Summe aus 4 gleichverteilten Bytes eines Xorshift32 -> annaehernd normalverteilt.
                // Wirkt vor der DAC-Skalierung, daher fuer alle Bittiefen gleich und zugleich als Dither.
                if (noise_gain) {
                    noise_prng ^= noise_prng << 13;
                    noise_prng ^= noise_prng >> 17;
                    noise_prng ^= noise_prng << 5;
                    int32_t g = (int32_t)(noise_prng & 0xFF) + (int32_t)((noise_prng >> 8) & 0xFF)
                              + (int32_t)((noise_prng >> 16) & 0xFF) + (int32_t)(noise_prng >> 24) - 510;
                    int64_t x = (int64_t)g * noise_gain;          // Q8
                    if (noise_tilt) {
                        noise_s1 += ((x - noise_s1) * noise_a1) >> 16;
                        noise_s2 += ((noise_s1 - noise_s2) * noise_a2) >> 16;
                        x = noise_s2;
                    }
                    mix += (int32_t)(x >> 8);
                }

                // Dynamische Skalierung basierend auf gewählter Bittiefe
                int32_t dac_val;
                if (bit_depth == 8) {
                    dac_val = mix / dac_divisor; // Originales Verhalten
                } else {
                    // Hochskalieren ohne Overflow (int64_t Cast), dann teilen.
                    // Erhält die Dynamik über den vollen Aussteuerungsbereich.
                    dac_val = (int32_t)(((int64_t)mix * (1 << (bit_depth - 8))) / dac_divisor);
                }

                // Hard Limiters
                if (dac_val > max_val) dac_val = max_val;
                if (dac_val < min_val) dac_val = min_val;
                
                if (dac_val < dac_min_int) dac_min_int = dac_val;
                if (dac_val > dac_max_int) dac_max_int = dac_val;

                // Ausgabe (1x für neue Raten, 2x für alte 10 MSPS Rückwärtskompatibilität)
                for (int k = 0; k < out_multiplier; k++) {
                    if (bit_depth == 8) {
                        ((int8_t*)dac_out)[out_idx++] = (int8_t)(dac_val + dac_offset);
                    } else {
                        // Alles über 8 Bit geht strikt als 16-Bit Sample raus
                        ((int16_t*)dac_out)[out_idx++] = (int16_t)(dac_val + dac_offset);
                    }
                }
            }
        }

        // Debug & Stats
        if (++debug_counter > 25) {
            printf("\033[H\033[J--- AM 32-BIT INT-MODULATOR (%d Kanäle) ---\n", num_transmitters);
            for(int i=0; i < num_transmitters; i++) {
                float mod_val = (fabsf(channels[i].last_min_in) > channels[i].last_max_in) ? 
                                 fabsf(channels[i].last_min_in) : channels[i].last_max_in;
                printf("CH %d [%d] %-6s: Freq: %7.1f kHz Ext-Gain: %4.2f | (slow AGC) Gain: %4.1fx | Eff. Mod: %5.1f%%\n", 
                        i, channels[i].port, channels[i].cquam ? "C-QUAM" : "AM", channels[i].freq/1000.0f, channels[i].external_gain, channels[i].gain, mod_val * 50.0f);
            }
            printf("----------------------------------------------------\n");
            printf("Processing-Model: Sample & Hold, 32-Bit Integer NCO/Mix\n");
            printf("Sampling: %g MSPS | Ausgabe: %d Bit (%s)\n", sample_rate_msps, bit_depth, bit_depth > 8 ? "int16_t" : "int8_t");
            if (noise_gain_q8) printf("Noise floor: SNR %.1f dB (Traeger in 9 kHz%s) | UDP 8890\n", noise_snr_shown, noise_tilt_shown ? " bei 1 MHz, P.372-Neigung" : ", weiss");
            else printf("Noise floor: aus (UDP 8890: \"<snr_db>[:<bw_khz>[:<tilt 0|1>]]\" / \"off\")\n");
            printf("DAC Out (%s): %6d / %6d (Safe: %d bis %d)\n", dac_unsigned ? "Unsigned" : "Signed",
                   dac_min_int + dac_offset, dac_max_int + dac_offset, min_val + dac_offset, max_val + dac_offset);
            debug_counter = 0;
        }

        // Bytes für send() berechnen (out_idx = Anzahl der Samples. Bei > 8 Bit = 2 Bytes/Sample)
        size_t bytes_to_send = out_idx * (bit_depth > 8 ? 2 : 1);
        send(client_fd, dac_out, bytes_to_send, 0);

        // --- PACING: Vorlauf begrenzen ---
        if (pacing) {
            cumulative_realtime_us += (double)out_idx / out_rate * 1e6;
            double lead_us = cumulative_realtime_us - (monotonic_us() - pace_start_us);
            if (lead_us > MAX_LEAD_US) sleep_us(lead_us - TARGET_LEAD_US);
        }
        // --- ENDE PACING ---
    }
    
    free(dac_out);
    return 0;
}
