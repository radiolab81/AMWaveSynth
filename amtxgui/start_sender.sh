#!/bin/bash
echo "--- MULTI-SENDER START ---"

# ************ SDR Settings ******************
SDR_DAC_BITS=${SDR_DAC_BITS:-8}
SDR_SAMPLERATE=${SDR_SAMPLERATE:-10.0}
SDR_IP=${SDR_IP:-127.0.0.1}
SDR_PORT=${SDR_PORT:-1234}
SDR_REMOTE_FL2k=${SDR_REMOTE_FL2k:-false}
SDR_CTRL_PORT=${SDR_CTRL_PORT:-5000}   # Control-Port von parlioSDR/smiSDR (nicht fl2k)
SDR_DAC_UNSIGNED=${SDR_DAC_UNSIGNED:-false}   # true = Offset-Binaer (0..2^bits-1) fuer R2R-DACs; false = signed (fl2k_tcp)
# ************ SDR Settings ******************

MOD_ARGS=""
USE_5MSPS_VERSION=false  # wird auf true gesetzt, sobald eine Frequenz > 1250 kHz vorkommt

# Wir verarbeiten die Argumente in Blöcken (Freq, BW, URL, Port [, Modus])
# Modus (optional): AM (Default) oder CQUAM (C-QUAM Stereo, Motorola)
while (( "$#" >= 4 )); do
    MODE="AM"
    SHIFT_N=4
    if [[ "${5^^}" =~ ^(AM|CQUAM|C-QUAM)$ ]]; then
        [[ "${5^^}" != "AM" ]] && MODE="CQUAM"
        SHIFT_N=5
    fi
    FREQ=$1
    BW=$(echo "$2 * 1000" | bc | cut -d'.' -f1)
    URL=$3
    PORT=$4

    # Prüfen, ob der Wert unter 50.000 liegt (dann ist es kHz)
    if [ "$FREQ" -lt 50000 ]; then
        FREQ_HZ=$((FREQ * 1000))
    else
        FREQ_HZ=$FREQ
    fi
    
    # Prüfung für 5MSPS: Grenzwert ist jetzt einheitlich 1.250.000 Hz
    if [ "$FREQ_HZ" -gt 1250000 ]; then
        USE_5MSPS_VERSION=true
    fi

    echo "Starte ffmpeg Instanz: $FREQ (-> $FREQ_HZ Hz) | BW: $BW Hz | Port: $PORT | Modus: $MODE"

    # C-QUAM Kanäle benötigen Stereo (interleaved L/R), AM Kanäle Mono
    if [ "$MODE" = "CQUAM" ]; then
        CH=2
        MOD_SUFFIX=":q"
    else
        CH=1
        MOD_SUFFIX=""
    fi
   
    # ffmpeg -i "$URL" -af "lowpass=f=${BW}000" -f mpegts udp://127.0.0.1:$PORT &
    ffmpeg -stream_loop -1 -re -i "$URL" -af "lowpass=f=${BW}, volume=0.8, acompressor=threshold=-10dB:ratio=4"   -f u8 -ar 25000 -ac $CH udp://127.0.0.1:$PORT &
    
    # Den String für am_modulator zusammenbauen
    #MOD_ARGS="$MOD_ARGS $PORT:$(($FREQ*1000))"
    # Den String für am_modulator zusammenbauen (nutzt die saubere Hz-Variable)
    MOD_ARGS="$MOD_ARGS $PORT:$FREQ_HZ$MOD_SUFFIX"

    shift $SHIFT_N # Die nächsten Parameter nehmen
done


if [ "$SDR_DAC_UNSIGNED" = true ]; then
    DAC_FORMAT_OPT="-U"
    if [[ "$SDR_REMOTE_FL2k" = true || ( "$SDR_IP" = "127.0.0.1" && "$SDR_PORT" = 1234 ) ]]; then
        echo "WARNUNG: SDR_DAC_UNSIGNED=true, die Einstellungen sehen aber nach fl2k_tcp aus (erwartet signed)."
    fi
else
    DAC_FORMAT_OPT=""
fi

# Sendet einen Befehl an den Control-Port (parlioSDR/smiSDR), je Befehl eine Verbindung.
# Nutzt /dev/tcp der bash, netcat wird nicht benoetigt.
sdr_cmd() {
    echo "SDR-Befehl an $SDR_IP:$SDR_CTRL_PORT: $1"
    timeout 2 bash -c 'exec 3<>"/dev/tcp/$0/$1" || exit 1; printf "%s\n" "$2" >&3; timeout 1 cat <&3; true' \
        "$SDR_IP" "$SDR_CTRL_PORT" "$1" 2>/dev/null \
        || echo "WARNUNG: Befehl '$1' nicht zugestellt (Port $SDR_CTRL_PORT nicht erreichbar?)"
    sleep 0.2
}

# Entscheidung, welcher Modulator gestartet wird
if [ "$USE_5MSPS_VERSION" = true ]; then
    echo "Frequenz > 1250 erkannt. Starte Modulator: ./am_modulator_5MSPS $MOD_ARGS"
    ./am_modulator_5MSPS -b $SDR_DAC_BITS -s $SDR_SAMPLERATE $DAC_FORMAT_OPT $MOD_ARGS &
else
    echo "Alle Frequenzen <= 1250. Starte Modulator: ./am_modulator $MOD_ARGS"
    ./am_modulator -b $SDR_DAC_BITS -s $SDR_SAMPLERATE $DAC_FORMAT_OPT $MOD_ARGS &
fi

sleep 3
if [[ "$SDR_IP" != "127.0.0.1" || "$SDR_PORT" != 1234 ]]; then
    echo "Starte socat Brücke: localhost:12345 -> $SDR_IP:$SDR_PORT"
    
    if [ "$SDR_REMOTE_FL2k" = true ]; then
       # Startet die Brücke SERVER -> [CLIENT -> socat -> SERVER] -> CLIENT im Hintergrund
       socat TCP4:localhost:12345,nodelay TCP4-LISTEN:1234,reuseaddr,nodelay &
    else
       # Gegenseite einstellen, BEVOR die Datenverbindung steht (ein Moduswechsel wuerde sie trennen)
       sdr_cmd "mode raw"
       if [ "$SDR_DAC_BITS" -gt 8 ]; then sdr_cmd "width 16"; else sdr_cmd "width 8"; fi
       sdr_cmd "rate $SDR_SAMPLERATE"
       # Startet die Brücke SERVER -> [CLIENT -> socat -> CLIENT] -> SERVER im Hintergrund
       # 'forever' sorgt dafür, dass socat bei Verbindungsabbruch neu versucht
       socat -u TCP4:localhost:12345,nodelay TCP4:$SDR_IP:$SDR_PORT,nodelay &
    fi
    
    SOCAT_PID=$!
fi

echo "--------------------------"
echo "Alle Prozesse gestartet. Drücke STRG+C zum Beenden."
# Das Script muss aktiv bleiben, damit xterm offen bleibt
while true; do sleep 5; done
