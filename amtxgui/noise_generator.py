#!/usr/bin/env python3
"""Rauschteppich-Generator (Band Noise Floor) fuer den AM-Modulator.

Sendet per UDP (Port 8890) den gewuenschten Traeger/Rausch-Abstand (SNR) an den
Modulator. Paketformat: "<snr_db>[:<bw_khz>[:<tilt>]]" oder "off".
(Ohne drittes Feld, also mit aelteren Skripten, bleibt das Rauschen weiss.)

SNR-Referenz im Modulator: unmodulierter Traeger (Ext-Gain 1.0) in der
Bezugsbandbreite (Default 9 kHz = europaeisches MW-Raster). Das Rauschen wirkt vor der
DAC-Skalierung (alle Bittiefen) und dient bei 8 Bit zugleich als Dither.

SPEKTRALE NEIGUNG (--tilt 1, Default; --tilt 0 = weiss wie bisher)
------------------------------------------------------------------
Mit tilt=1 ist das Rauschen nicht mehr weiss, sondern faellt wie Man-made-Noise nach
[P.372] mit Fam = c - 27,7*log10(f_MHz), also Leistungsdichte ~ f^-2,77. Der SNR-Wert
gilt dann BEI 1 MHz; Richtwerte fuer den Abstand ggue. 1 MHz: 200 kHz ca. -19 dB,
500 kHz ca. -8 dB, 1,6 MHz ca. +6 dB (Langwelle bekommt also deutlich mehr Rauschen).
Der Modulator naehert die Gerade mit zwei Ein-Pol-Tiefpaessen (150 kHz / 400 kHz) an;
nachgemessen mit 8 Traegern: Abweichung von der Geraden <= 1 dB zwischen 200 kHz und
2 MHz (5 MSPS). Unterhalb 150 kHz bleibt das Spektrum flach (P.372 gilt dort ohnehin
nicht mehr, siehe unten).
GRENZEN: * Die Neigung wird auf das gesamte Gauss-Rauschen angewandt, also auch auf den
atmosphaerischen Anteil, dessen Frequenzgang in P.372 anders verlaeuft (nicht ausgelesen)
[ANNAHME]. * Die Neigung verschiebt Rauschleistung zu tiefen Frequenzen; die Gesamtleistung
steigt je nach NCO-Rate um ca. 6-14 dB ggue. weiss. Bei EINEM Sender und niedrigem SNR
(< ca. 35 dB) kann der DAC dadurch clippen (Anzeige "DAC Out" im Modulator beachten);
mit mehreren Sendern ist der Headroom unkritisch. * Drahtfunk (TD-HF, Filodiffusione,
Biennophone) hat kein atmosphaerisches Rauschen: dort Rauschen aus oder sehr niedrig.

MODELL DER PROFILE (Standort x Tageszeit)
-----------------------------------------
Das Gesamtrauschen ist die Leistungssumme aus
  * Man-made-Noise (Standort)        -> Fam_man
  * atmosphaerischem Rauschen (Zeit) -> Fam_atm
alle Werte in dB ueber kT0*b (b = Bezugsbandbreite), bei 1 MHz. Der Traeger-Rausch-
Abstand ergibt sich zu

    SNR = CARRIER_DB - 10*log10(10^(Fam_man/10) + 10^(Fam_atm/10))

CARRIER_DB ist der Pegel des Referenztraegers in dB ueber kT0*b (Default 110, siehe
--carrier). Es ist der Pegel eines kraeftigen Ortssenders am Empfaenger.

HERKUNFT DER ZAHLEN  (Stand der Recherche, 04.12.2026)
-------------------------------------------------------
[P.372]  Man-made-Noise bei 1 MHz, Fam = c - d*log10(f_MHz), also Fam = c bei 1 MHz:
         Stadt 76,8 | Wohngebiet 72,5 | Laendlich 67,2 | Ruhig laendlich 53,6 dB.
         ITU-R P.372-13 "Radio noise", Tabelle 1 (gilt laut Text 0,3-250 MHz, ausser
         "ruhig laendlich"; Messungen aus den 1970ern). P.372 nennt KEINEN
         Tag/Nacht-Gang fuer Man-made-Noise.
         https://www.itu.int/dms_pubrec/itu-r/rec/p/R-REC-P.372-13-201609-S!!PDF-E.pdf
         Hinweis: P.372-13 ist laut ITU "Superseded"; es gibt neuere Ausgaben (bis P.372-18,
         09/2026). Ob sich Tabelle 1 oder die atmosphaerischen Kurven dort geaendert haben,
         wurde NICHT geprueft.
         Die Konstante d = 27,7 (Business/Residential/Rural; 28,6 bei "ruhig laendlich") ist
         dieselbe Tabelle 1 und liefert die Neigung (--tilt).
[EXTASIS] Qualitativ: atmosphaerisches Rauschen ist nachts hoeher (keine Absorption durch
         die D-Schicht); bei 1 MHz variiert Fam im Tagesverlauf um ca. 40 dB (Winter) bzw.
         35 dB (Sommer); an ruhigen Standorten begrenzt tagsueber Man-made-Noise, nachts
         atmosphaerisches Rauschen.   https://arxiv.org/pdf/1903.02792
[ANNAHME] Alles Uebrige ist eine GESTALTUNGSANNAHME und NICHT belegt:
         * die absoluten Werte von Fam_atm je Tageszeit (Spanne Tag->Nacht ~35-40 dB
           lehnt sich an [EXTASIS] an; die Diagramme in P.372 Abb. 15a-38a wurden nicht
           ausgelesen),
         * CARRIER_DB = 110 dB,
         * ein hoeherer Man-made-Pegel am Tag durch menschliche Aktivitaet: plausibel,
           aber in keiner der gefundenen Quellen quantifiziert - daher NICHT modelliert,
         * die Drift-Werte,
         * die Gleichbehandlung von Man-made- und atmosphaerischem Anteil bei der Neigung,
         * der Offset --atm-offset (siehe dort).
Die ausgegebenen SNR-Werte sind daher Richtwerte fuer ein glaubwuerdiges Klangbild,
keine Messwerte.
"""
import argparse
import math
import random
import socket
import time

REF_BW_KHZ = 9.0
CARRIER_DB = 110.0  # [ANNAHME] Referenztraeger in dB ueber kT0*b

# Standort: Man-made-Noise bei 1 MHz, dB ueber kT0*b   [P.372, Tabelle 1]
ENVIRONMENTS = {
    "1": {"key": "stadt",      "name": "Stadt / Business",   "fam_man": 76.8,
          "desc": "Dichte Bebauung, viele Netzteile, Beleuchtung, Industrie."},
    "2": {"key": "wohngebiet", "name": "Wohngebiet",         "fam_man": 72.5,
          "desc": "Vorort, Haushaltsgeraete, Freileitungen."},
    "3": {"key": "land",       "name": "Laendlich",          "fam_man": 67.2,
          "desc": "Wenige Stoerer, Landwirtschaft, Hoeppelleitungen."},
    "4": {"key": "ruhig",      "name": "Ruhig laendlich",    "fam_man": 53.6,
          "desc": "Abgelegener Standort (P.372 selbst warnt: Gueltigkeitsbereich ueberschritten)."},
}

# Tageszeit: atmosphaerisches Rauschen bei 1 MHz, dB ueber kT0*b   [ANNAHME, Spanne nach EXTASIS]
TIMES = {
    "1": {"key": "tag",        "name": "Tag",
          "fam_atm": 40.0, "desc": "D-Schicht daempft Fern-QRN, atmosph. Rauschen vernachlaessigbar."},
    "2": {"key": "daemmerung", "name": "Daemmerung / Abend",
          "fam_atm": 58.0, "desc": "D-Schicht baut ab, Fern-QRN kommt zunehmend durch."},
    "3": {"key": "nacht",      "name": "Nacht",
          "fam_atm": 75.0, "desc": "Keine D-Schicht-Absorption, QRN weltweit hoerbar."},
    "4": {"key": "gewitter",   "name": "Nacht, Gewittersaison",
          "fam_atm": 85.0, "desc": "Sommer-/Tropen-Gewitteraktivitaet im Raumwellenbereich."},
}


def power_sum_db(a, b):
    return 10.0 * math.log10(10.0 ** (a / 10.0) + 10.0 ** (b / 10.0))


def profile(env, tm, carrier_db, atm_offset=0.0):
    tm = dict(tm, fam_atm=tm["fam_atm"] + atm_offset)
    total = power_sum_db(env["fam_man"], tm["fam_atm"])
    snr = carrier_db - total
    # Drift: staerker, wenn atmosphaerisches Rauschen mitbestimmt (Gewitter schwanken)  [ANNAHME]
    drift = 3.0 if tm["fam_atm"] >= env["fam_man"] - 4.0 else 1.5
    dominant = "atmosph." if tm["fam_atm"] > env["fam_man"] + 1.0 else \
               ("Man-made" if env["fam_man"] > tm["fam_atm"] + 1.0 else "gemischt")
    return snr, drift, total, dominant


def print_table(carrier_db, atm_offset=0.0):
    print(f"Referenztraeger: {carrier_db:g} dB ueber kT0*b ({REF_BW_KHZ:g} kHz)  [Annahme]"
          + (f", atmosph. Anteil {atm_offset:+g} dB" if atm_offset else "") + "\n")
    head = " " * 22 + "".join(f"[{k}] {t['key']:<15}" for k, t in TIMES.items())
    print(head)
    for ek, e in ENVIRONMENTS.items():
        row = f"[{ek}] {e['name']:<18}"
        for tk, t in TIMES.items():
            snr, _, _, dom = profile(e, t, carrier_db, atm_offset)
            row += f"{snr:5.1f} dB ({dom[:4]}) "
        print(row)
    print("\nQuellen / Annahmen: siehe Kopf dieser Datei (Man-made nach ITU-R P.372, Rest Annahme).\n")


def send(sock, ip, port, text):
    sock.sendto(text.encode("utf-8"), (ip, port))


def main():
    ap = argparse.ArgumentParser(description="Rauschteppich-Generator (Standort x Tageszeit) fuer den AM Modulator")
    ap.add_argument("-i", "--ip", default="127.0.0.1", help="Ziel-IP des Modulators (Default: 127.0.0.1)")
    ap.add_argument("-p", "--port", type=int, default=8890, help="Ziel-UDP-Port des Rauschgenerators (Default: 8890)")
    ap.add_argument("-e", "--env", choices=sorted(ENVIRONMENTS), help="Standort 1-4 (Stadt, Wohngebiet, Laendlich, Ruhig)")
    ap.add_argument("-z", "--time", choices=sorted(TIMES), dest="tod", help="Tageszeit 1-4 (Tag, Daemmerung, Nacht, Gewittersaison)")
    ap.add_argument("-s", "--snr", type=float, help="SNR in dB direkt vorgeben (ueberschreibt Standort/Tageszeit)")
    ap.add_argument("-d", "--drift", type=float, help="Pegeldrift-Skala in dB (0 = konstant); effektive Standardabweichung ca. 0,34 x Wert")
    ap.add_argument("-c", "--carrier", type=float, default=CARRIER_DB,
                    help=f"Pegel des Referenztraegers in dB ueber kT0*b (Default: {CARRIER_DB:g}, Annahme)")
    ap.add_argument("-b", "--bw", type=float, default=REF_BW_KHZ, help="Bezugsbandbreite in kHz (Default: 9)")
    ap.add_argument("--tilt", type=int, choices=(0, 1), default=1,
                    help="1 = P.372-Neigung (SNR gilt bei 1 MHz, Default), 0 = weisses Rauschen wie frueher")
    ap.add_argument("--atm-offset", type=float, default=0.0, dest="atm_offset",
                    help="dB-Offset auf den atmosphaerischen Anteil (Default 0). Laeuft parallel der "
                         "sferics_generator, steckt dessen Impulsleistung schon in Fam_atm; dann z.B. -6 "
                         "(ANNAHME, nicht belegt), damit sie nicht doppelt gezaehlt wird")
    ap.add_argument("-t", "--interval", type=float, default=0.5, help="Update-Intervall in s (Default: 0.5)")
    ap.add_argument("--table", action="store_true", help="Nur die SNR-Tabelle ausgeben und beenden")
    ap.add_argument("--off", action="store_true", help="Rauschen ausschalten und beenden")
    ap.add_argument("--keep", action="store_true", help="Rauschen beim Beenden NICHT abschalten")
    args = ap.parse_args()

    if args.table:
        print_table(args.carrier, args.atm_offset)
        return

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)

    if args.off:
        send(sock, args.ip, args.port, "off")
        print("Rauschteppich aus.")
        return

    print("=== RAUSCHTEPPICH GENERATOR ===")
    print_table(args.carrier, args.atm_offset)

    if args.snr is not None:
        base, drift, name = args.snr, 0.0, f"Manuell ({args.snr:.1f} dB)"
    else:
        ek, tk = args.env, args.tod
        if not ek:
            for k, e in ENVIRONMENTS.items():
                print(f"[{k}] {e['name']} - {e['desc']}")
            ek = input("\nStandort waehlen (1-4) [2]: ").strip() or "2"
            if ek not in ENVIRONMENTS:
                print("Ungueltige Wahl, nehme 2 (Wohngebiet).")
                ek = "2"
        if not tk:
            for k, t in TIMES.items():
                print(f"[{k}] {t['name']} - {t['desc']}")
            tk = input("\nTageszeit waehlen (1-4) [2]: ").strip() or "2"
            if tk not in TIMES:
                print("Ungueltige Wahl, nehme 2 (Daemmerung).")
                tk = "2"
        env, tm = ENVIRONMENTS[ek], TIMES[tk]
        base, drift, total, dom = profile(env, tm, args.carrier, args.atm_offset)
        name = f"{env['name']} / {tm['name']} (Rauschen {total:.1f} dB ueber kT0b, dominiert: {dom})"
    if args.drift is not None:
        drift = args.drift

    print(f"\nStarte Rauschteppich: {name}\nBasis-SNR {base:.1f} dB, Drift {drift:.1f} dB, Bezug {args.bw:g} kHz, "
          + ("P.372-Neigung (SNR gilt bei 1 MHz)" if args.tilt else "weiss"))
    print(f"Sende UDP-Pakete an {args.ip}:{args.port} (Abbruch mit CTRL+C)\n")

    level = base
    try:
        while True:
            if drift > 0:
                # Mean-reverting Random Walk um die Basis
                level += 0.1 * (base - level) + random.gauss(0.0, drift * 0.15)
                level = max(base - 3 * drift, min(base + 3 * drift, level))
            else:
                level = base
            send(sock, args.ip, args.port, f"{level:.2f}:{args.bw:g}:{args.tilt}")
            print(f"\rSNR {level:6.1f} dB", end="", flush=True)
            time.sleep(args.interval)
    except KeyboardInterrupt:
        if not args.keep:
            send(sock, args.ip, args.port, "off")
            print("\nSimulation beendet, Rauschteppich aus.")
        else:
            print("\nSimulation beendet, Rauschteppich bleibt aktiv.")
    finally:
        sock.close()


if __name__ == "__main__":
    main()
