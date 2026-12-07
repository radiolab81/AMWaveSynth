#!/usr/bin/env python3
"""Sferics-/Blitz-Generator fuer den AM-Modulator (UDP Port 8889, Format "<amp>:<decay_ms>").

WAS decay_ms BEDEUTET
---------------------
Der Modulator laesst die Burst-Huellkurve exponentiell abklingen, sodass sie nach decay_ms
auf 1 % (-40 dB) gefallen ist (Zeitkonstante tau = decay_ms / 4,6). Seit dem Q30-Fix im
Modulator gilt der Wert unabhaengig von der NCO-Rate genau so; vorher wurde die Dauer
unbeabsichtigt auf ca. 1,3-13 ms (je nach NCO-Rate) gekappt, und jeder Burst wurde an der
20-ms-Chunk-Grenze abgeschnitten.

WIE DIE PROFILE AUFGEBAUT SIND  (Aenderung gegenueber der ersten Fassung)
------------------------------------------------------------------------
* Ein einzelner Stroke strahlt nur ca. 10-100 us ab. Im MW-Empfaenger (9 kHz ZF) wird daraus
  ein Knacken von ca. 0,1 bis wenige ms. Deshalb ist die Abklingzeit eines Einzelstrokes jetzt
  0,4-8 ms (log-gleichverteilt, je nach Profil); frueher waren es 5-60 ms.
* Mit der Wahrscheinlichkeit cluster_prob wird ein Stroke stattdessen als laenger
  nachklingender Puls-Cluster (decay 10-40 ms) gesendet (Intracloud-/Mehrwege-Nachhall).
  [ANNAHME: Werte gestaltet, nicht belegt.]
* Die Abstaende zwischen Flashes sind exponentialverteilt (Poisson-Ankunft) statt
  gleichverteilt; die Mittelwerte entsprechen den alten Intervall-Mitten.
* Die Abstaende zwischen Strokes eines Flashes sind log-normalverteilt um 60 ms
  (Streuung sigma_ln = 0,5, begrenzt auf 10-300 ms). Der Median von ca. 60 ms entspricht
  gaengigen Literaturwerten (Rakov/Uman, aus dem Gedaechtnis, nicht einzeln nachgeschlagen).
* Die Amplituden sind log-normalverteilt (Median = geometrisches Mittel der alten Spanne,
  sigma_ln = 0,6), also mit einem Auslaeufer zu seltenen sehr lauten Blitzen. Spaetere
  Strokes eines Flashes sind meist schwaecher (x0,5-0,9). Obergrenze 60000 (Modulator-Clamp).

NICHT MODELLIERT: Das Spektrum des Modulators ist weiss, ein echter Blitz faellt oberhalb
einiger 10 kHz grob mit 1/f. Langwelle bekommt hier also zu wenig Sferics-Energie ggue.
Mittelwelle. Alle Zahlen dieser Profile sind Gestaltungswerte fuer ein glaubwuerdiges
Klangbild, keine Messwerte.

ZUSAMMENSPIEL MIT noise_generator.py: Das atmosphaerische Rauschen Fam_atm dort enthaelt die
Leistung der Blitze bereits. Laufen beide Generatoren gleichzeitig, ist dessen Option
--atm-offset (z.B. -6) sinnvoll, damit sie nicht doppelt gezaehlt wird.
"""
import argparse
import math
import random
import socket
import time

PROFILES = {
    "1": {
        "name": "Quiet (Mid-Latitude / Winter)",
        "desc": "Seltene, weit entfernte Blitze. Sehr ruhiges Band.",
        "flash_interval_mean_sec": 5.5,
        "strokes_per_flash": (1, 2),
        "amp_median": 173, "amp_sigma_ln": 0.6,
        "decay_ms": (0.4, 2.0),
        "cluster_prob": 0.05,
    },
    "2": {
        "name": "Moderate (Typischer Sommerabend)",
        "desc": "Gelegentliches, mittleres Rumpeln. Typisch fuer AM-Rundfunk.",
        "flash_interval_mean_sec": 2.25,
        "strokes_per_flash": (1, 4),
        "amp_median": 458, "amp_sigma_ln": 0.6,
        "decay_ms": (0.5, 3.0),
        "cluster_prob": 0.08,
    },
    "3": {
        "name": "Poor (Tropical / Hohe Gewitteraktivitaet)",
        "desc": "Starkes, haeufiges Krachen. Stoert den Empfang merklich.",
        "flash_interval_mean_sec": 0.75,
        "strokes_per_flash": (2, 5),
        "amp_median": 849, "amp_sigma_ln": 0.6,
        "decay_ms": (0.8, 5.0),
        "cluster_prob": 0.12,
    },
    "4": {
        "name": "Severe (Lokales Gewitter / Nahbereich)",
        "desc": "Extrem lautes, fast durchgehendes Prasseln. Clipping moeglich (gewollt).",
        "flash_interval_mean_sec": 0.3,
        "strokes_per_flash": (3, 8),
        "amp_median": 1581, "amp_sigma_ln": 0.6,
        "decay_ms": (1.0, 8.0),
        "cluster_prob": 0.20,
    },
}

STROKE_PAUSE_MEDIAN_MS = 60.0
STROKE_PAUSE_SIGMA_LN = 0.5
CLUSTER_DECAY_MS = (10.0, 40.0)
AMP_MIN, AMP_MAX = 20.0, 60000.0


def log_uniform(lo, hi):
    return math.exp(random.uniform(math.log(lo), math.log(hi)))


def draw_amp(profile):
    return min(AMP_MAX, max(AMP_MIN, random.lognormvariate(math.log(profile["amp_median"]),
                                                           profile["amp_sigma_ln"])))


def draw_decay(profile):
    if random.random() < profile["cluster_prob"]:
        return log_uniform(*CLUSTER_DECAY_MS)
    return log_uniform(*profile["decay_ms"])


def draw_pause_ms():
    return min(300.0, max(10.0, random.lognormvariate(math.log(STROKE_PAUSE_MEDIAN_MS),
                                                      STROKE_PAUSE_SIGMA_LN)))


def send_sferic(sock, ip, port, amp, decay):
    """Sendet exakt das Format, das der C-Modulator erwartet."""
    msg = f"{amp:.1f}:{decay:.2f}".encode('utf-8')
    sock.sendto(msg, (ip, port))


def main():
    parser = argparse.ArgumentParser(description="Sferics/Lightning Generator fuer AM Modulator")
    parser.add_argument("-i", "--ip", default="127.0.0.1", help="Ziel-IP des Modulators (Default: 127.0.0.1)")
    parser.add_argument("-p", "--port", type=int, default=8889, help="Ziel-UDP-Port des Modulators (Default: 8889)")
    parser.add_argument("-m", "--mode", choices=["1", "2", "3", "4"], help="Profil direkt auswaehlen")
    parser.add_argument("-r", "--rate", type=float, default=1.0,
                        help="Faktor auf die Blitzrate des Profils (2 = doppelt so viele Blitze, Default 1)")
    args = parser.parse_args()
    if args.rate <= 0:
        parser.error("--rate muss > 0 sein")

    print("=== SFERICS GENERATOR ===")
    for key, prof in PROFILES.items():
        print(f"[{key}] {prof['name']} - {prof['desc']}")

    choice = args.mode
    if not choice:
        choice = input("\nBitte Profil waehlen (1-4): ")
        if choice not in PROFILES:
            print("Ungueltige Wahl. Starte mit Profil 2 (Moderate).")
            choice = "2"

    prof = PROFILES[choice]
    mean_wait = prof["flash_interval_mean_sec"] / args.rate
    print(f"\nStarte Simulation: {prof['name']} (im Mittel alle {mean_wait:.2f} s ein Flash)")
    print(f"Sende UDP-Pakete an {args.ip}:{args.port} (Abbruch mit CTRL+C)\n")

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)

    try:
        flash_count = 0
        while True:
            # 1. Naechster Flash: Poisson-Ankunft (exponentialverteilter Abstand)
            wait_sec = random.expovariate(1.0 / mean_wait)
            time.sleep(wait_sec)

            # 2. Anzahl Teilentladungen (Strokes) dieses Flashes
            strokes = random.randint(*prof["strokes_per_flash"])
            print(f"Gewitter-Ereignis #{flash_count}: {strokes} Entladungen (Abstand zum vorigen {wait_sec:.2f}s)")

            for s in range(strokes):
                amp = draw_amp(prof)
                if s > 0:
                    amp *= random.uniform(0.5, 0.9)  # Folge-Strokes meist schwaecher
                decay = draw_decay(prof)
                send_sferic(sock, args.ip, args.port, amp, decay)

                if s < strokes - 1:
                    time.sleep(draw_pause_ms() / 1000.0)

            flash_count += 1

    except KeyboardInterrupt:
        print("\nSimulation beendet.")
    finally:
        sock.close()


if __name__ == "__main__":
    main()
