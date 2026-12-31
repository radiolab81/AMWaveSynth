// g++ -O2 -o amtxgui_fltk amtxgui_fltk.cpp `fltk-config --use-images --use-forms --cxxflags --ldflags`
// static build: 
// sudo apt-get update
// sudo apt-get install libx11-dev libxext-dev libxinerama-dev libxft-dev \
//                     libxcursor-dev libxrender-dev libxfixes-dev \
//                     libpng-dev libjpeg-dev libfontconfig1-dev zlib1g-dev
// g++ -O2 -o amtxgui_fltk amtxgui_fltk.cpp $(fltk-config --use-images --use-forms --cxxflags --ldstaticflags)
#include <FL/Fl.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Table_Row.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Choice.H>
#include <FL/Fl_Input_Choice.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Native_File_Chooser.H>
#include <FL/fl_draw.H>
#include <FL/fl_ask.H>
#include <sys/wait.h>
#include <iostream>
#include <vector>
#include <string>
#include <map>
#include <fstream>
#include <sstream>
#include <regex>
#include <algorithm>
#include <cstdlib>

struct Station { std::string freq, bw, name, url, mode = "AM"; };  // mode: "AM" oder "C-QUAM"

static std::string norm_mode(const std::string& m) {
    std::string u; for (char c : m) u += (char)toupper((unsigned char)c);
    return u.find("QUAM") != std::string::npos ? "C-QUAM" : "AM";
}

struct LangSet {
    std::string win_title, col_freq, col_bw, col_name, col_url, btn_start, btn_stop, status_label, 
                 menu_file, menu_load, menu_save, menu_sender, menu_add, menu_del, menu_lang,
                 dlg_title, dlg_plan, dlg_freq, dlg_bw, dlg_prog, dlg_url, dlg_btn, err_freq, err_title,
                 menu_mod, menu_settings, set_title, set_bits, set_unsigned, set_rate, set_sdrip, set_sdrport, set_remote, set_fl2k_auto, set_fl2k, set_note, dlg_save;
};

void trim_r(std::string &s) {
    s.erase(std::remove(s.begin(), s.end(), '\r'), s.end());
    s.erase(std::remove(s.begin(), s.end(), '\n'), s.end());
}

std::string clean_str(std::string v) {
    std::regex re("(\\d+(\\.\\d+)?)"); std::smatch m;
    return std::regex_search(v, m, re) ? m.str(1) : "0";
}

std::map<std::string, LangSet> LANGUAGES = {
    {"DE", {"AM Transmission Multi-Stream Control", "Frequenz", "Bandbreite", "Programmname", "URL", "ALLE Sender STARTEN", "ALLE Sender STOPPEN", "Modulator Status (fl2k_tcp or ext.SDR):", "Datei", "Laden", "Speichern", "Sender", "Hinzufügen", "Entfernen", "Sprache", "Sender-Parameter", "Frequenzplan:", "Frequenz:", "Audiobandbreite:", "Programm wählen:", "Programm-URL:", "Hinzufügen", "Frequenz belegt!", "Fehler",
            "Modulator", "Einstellungen ...", "Modulator-Einstellungen", "DAC-Bittiefe:", "DAC-Ausgabe unsigned (Offset-Binär für R2R, nicht für fl2k_tcp)", "Samplerate (MSPS):", "SDR-IP (Brücke):", "SDR-Port:", "Remote-fl2k-Modus", "fl2k-Skript automatisch starten", "fl2k-Befehl:", "Änderungen gelten ab dem nächsten Start der Sender.", "Speichern"}},
    {"EN", {"AM Transmission Multi-Stream Control", "Frequency", "Bandwidth", "Program Name", "URL", "START ALL STATIONS", "STOP ALL STATIONS", "Modulator Status (fl2k_tcp or ext.SDR):", "File", "Load", "Save", "Station", "Add", "Remove", "Language", "Station Parameters", "Frequency Plan:", "Frequency:", "Audio Bandwidth:", "Select Program:", "Program URL:", "Add", "Frequency occupied!", "Error",
            "Modulator", "Settings ...", "Modulator Settings", "DAC bit depth:", "Unsigned DAC output (offset binary for R2R, not for fl2k_tcp)", "Sample rate (MSPS):", "SDR IP (bridge):", "SDR port:", "Remote fl2k mode", "Start fl2k script automatically", "fl2k command:", "Changes apply the next time the stations are started.", "Save"}},
    {"FR", {"AM Transmission Multi-Stream Control", "Fréquence", "Bande passante", "Nom du programme", "URL", "DÉMARRER TOUS LES ÉMETTEURS", "ARRÊTER TOUS LES ÉMETTEURS", "Statut du modulateur (fl2k_tcp or ext.SDR) :", "Fichier", "Charger", "Enregistrer", "Émetteur", "Ajouter", "Supprimer", "Langue", "Paramètres de l'émetteur", "Plan de fréquences :", "Fréquence :", "Bande passante audio :", "Choisir le programme :", "URL du programme :", "Ajouter", "Fréquence occupée !", "Erreur",
            "Modulateur", "Paramètres ...", "Paramètres du modulateur", "Profondeur DAC :", "Sortie DAC non signée (binaire décalé pour R2R, pas pour fl2k_tcp)", "Fréquence d'échantillonnage (MSPS) :", "IP du SDR (pont) :", "Port du SDR :", "Mode fl2k distant", "Lancer le script fl2k automatiquement", "Commande fl2k :", "Les changements s’appliquent au prochain démarrage des émetteurs.", "Enregistrer"}},
    {"IT", {"AM Transmission Multi-Stream Control", "Frequenza", "Larghezza di banda", "Nome programma", "URL", "AVVIA TUTTE LE STAZIONI", "FERMA TUTTE LE STAZIONI", "Stato modulatore (fl2k_tcp or ext.SDR):", "File", "Carica", "Salva", "Stazione", "Aggiungi", "Rimuovi", "Lingua", "Parametri della stazione", "Piano di frequenza:", "Frequenza:", "Larghezza di banda audio:", "Seleziona programma:", "URL del programma:", "Aggiungi", "Frequenza occupata!", "Errore",
            "Modulatore", "Impostazioni ...", "Impostazioni del modulatore", "Profondità DAC:", "Uscita DAC senza segno (binario con offset per R2R, non per fl2k_tcp)", "Frequenza di campionamento (MSPS):", "IP SDR (ponte):", "Porta SDR:", "Modo fl2k remoto", "Avvia automaticamente lo script fl2k", "Comando fl2k:", "Le modifiche valgono dal prossimo avvio delle stazioni.", "Salva"}},
    {"JA", {"AMマルチストリーム送信制御", "周波数", "帯域幅", "番組名", "URL", "全送信機を開始", "全送信機を停止", "変調器ステータス (fl2k_tcp or ext.SDR):", "ファイル", "読み込み", "保存", "送信局", "追加", "削除", "言語 (Language)", "送信パラメータ", "周波数プラン:", "周波数:", "音声帯域幅:", "番組を選択:", "番組URL:", "追加", "周波数が重複しています！", "エラー",
            "変調器", "設定 ...", "変調器の設定", "DAC ビット深度:", "DAC 出力を符号なしにする (R2R 用オフセットバイナリ、fl2k_tcp では使用不可)", "サンプルレート (MSPS):", "SDR の IP (ブリッジ):", "SDR ポート:", "リモート fl2k モード", "fl2k スクリプトを自動起動", "fl2k コマンド:", "変更は次回の送信開始時から有効になります。", "保存"}}
};

class StatusLight : public Fl_Box {
public:
    StatusLight(int x, int y, int w, int h) : Fl_Box(x, y, w, h) {}
    void draw() override {
        fl_color(parent()->color()); fl_rectf(x(), y(), w(), h());
        fl_color(color()); fl_pie(x()+5, y()+5, w()-10, h()-10, 0, 360);
        fl_color(FL_BLACK); fl_arc(x()+5, y()+5, w()-10, h()-10, 0, 360);
    }
};

class StationTable : public Fl_Table_Row {
    bool in_fit = false;
public:
    std::vector<Station> data;
    StationTable(int x, int y, int w, int h) : Fl_Table_Row(x, y, w, h) {
        cols(5); col_header(1); col_width_all(110); col_width(3, 400); col_width(4, 80); col_resize(1); end();
    }
    // Die URL-Spalte (Index 3) füllt den Rest der Tabellenbreite (mind. 150 px), alle anderen Spalten behalten ihre Breite.
    // tiw = nutzbare Innenbreite der Tabelle (ohne Rahmen und ggf. vertikale Scrollbar).
    static const int STRETCH_COL = 3;
    void fit_url_col() {
        if (in_fit) return;
        int others = 0;
        for (int c = 0; c < cols(); c++) if (c != STRETCH_COL) others += col_width(c);
        int avail = tiw - others;
        if (avail < 150) avail = 150;
        if (avail != col_width(STRETCH_COL)) { in_fit = true; col_width(STRETCH_COL, avail); in_fit = false; }
    }
    void resize(int X, int Y, int W, int H) override { Fl_Table_Row::resize(X, Y, W, H); fit_url_col(); }
    void draw_cell(TableContext context, int R, int C, int X, int Y, int W, int H) override {
        switch (context) {
            case CONTEXT_RC_RESIZE: fit_url_col(); break;   // auch nach Spaltenziehen / Scrollbar-Wechsel
            case CONTEXT_COL_HEADER: 
                fl_push_clip(X, Y, W, H); fl_draw_box(FL_THIN_UP_BOX, X, Y, W, H, FL_BACKGROUND_COLOR);
                fl_color(FL_BLACK); { const char* h[] = {"Freq", "BW", "Name", "URL", "Mode"}; fl_draw(h[C], X, Y, W, H, FL_ALIGN_CENTER); }
                fl_pop_clip(); break;
            case CONTEXT_CELL:
                fl_push_clip(X, Y, W, H); fl_color(row_selected(R) ? FL_SELECTION_COLOR : FL_WHITE); fl_rectf(X, Y, W, H);
                fl_color(FL_BLACK); { std::string s = (C==0?data[R].freq:C==1?data[R].bw:C==2?data[R].name:C==3?data[R].url:data[R].mode); fl_draw(s.c_str(), X+5, Y, W, H, FL_ALIGN_LEFT); }
                fl_pop_clip(); break;
            default: break;
        }
    }
};

class SenderDialog : public Fl_Double_Window {
    Fl_Choice *c_plan, *c_mode; Fl_Input_Choice *c_freq, *c_bw, *c_name; Fl_Input *i_url; bool confirmed = false;
    std::map<std::string, std::string> db; std::vector<std::string> exist; const LangSet& L;
public:
    bool is_confirmed() const { return confirmed; } 

    SenderDialog(const LangSet& lang, const std::map<std::string, std::string>& station_db, std::vector<std::string> existing, Station* edit_data = nullptr) 
        : Fl_Double_Window(480, 290, lang.dlg_title.c_str()), db(station_db), exist(existing), L(lang) {
        set_modal();
        c_plan = new Fl_Choice(150, 10, 300, 25, L.dlg_plan.c_str());
        const char* p[]={"Europa (9 kHz Raster)","USA (10 kHz Raster)","CH HF-Telefonrundspruch","IT Filodiffusione (RAI)","Manuelle Eingabe"};
        for(auto x:p) c_plan->add(x); c_plan->callback(update_freq_cb, this);

        c_freq = new Fl_Input_Choice(150, 40, 300, 25, L.dlg_freq.c_str());
        c_bw = new Fl_Input_Choice(150, 70, 300, 25, L.dlg_bw.c_str());
        const char* bws[]={"4.5 kHz","5.0 kHz","6.0 kHz","7.0 kHz","9.0 kHz","10.0 kHz","12.0 kHz"};
        for(auto b:bws) c_bw->add(b); c_bw->value("4.5 kHz");

        c_name = new Fl_Input_Choice(150, 100, 300, 25, L.dlg_prog.c_str());
        for(auto const& [n,u]:db) c_name->add(n.c_str());
        c_name->callback([](Fl_Widget*, void* d){ 
            SenderDialog* o=(SenderDialog*)d; if(o->c_name->value()) o->i_url->value(o->db[o->c_name->value()].c_str());
        }, this);

        i_url = new Fl_Input(150, 130, 300, 25, L.dlg_url.c_str());
        c_mode = new Fl_Choice(150, 160, 300, 25, "Modulation:");
        c_mode->add("AM"); c_mode->add("C-QUAM"); c_mode->value(0);
        Fl_Button* b = new Fl_Button(150, 210, 180, 40, L.dlg_btn.c_str());
        b->callback(confirm_cb, this); 
        c_plan->value(0); 
        update_freq_cb(NULL, this); 

        // bestehende Eintraege editieren
        if (edit_data) {
            c_plan->value(4); // Manuelle Eingabe
            c_freq->value(edit_data->freq.c_str());
            c_bw->value(edit_data->bw.c_str());
            c_name->value(edit_data->name.c_str());
            i_url->value(edit_data->url.c_str());
            c_mode->value(norm_mode(edit_data->mode) == "C-QUAM" ? 1 : 0);
        }

        end();
    }

    static void update_freq_cb(Fl_Widget*, void* d) {
        SenderDialog* o=(SenderDialog*)d; o->c_freq->clear(); int v=o->c_plan->value();
        if(v==0){ for(int f=153;f<=279;f+=9)o->c_freq->add((std::to_string(f)+" kHz").c_str()); for(int f=531;f<=1602;f+=9)o->c_freq->add((std::to_string(f)+" kHz").c_str()); }
        else if(v==1){ for(int f=530;f<=1700;f+=10)o->c_freq->add((std::to_string(f)+" kHz").c_str()); }
        else if(v==2){ const char* f[]={"175 kHz","208 kHz","241 kHz","274 kHz","307 kHz","340 kHz"}; for(auto x:f)o->c_freq->add(x); }
        else if(v==3){ const char* f[]={"178 kHz","211 kHz","244 kHz","277 kHz","310 kHz","343 kHz"}; for(auto x:f)o->c_freq->add(x); }
        if(v==4) o->c_freq->value(""); else if(o->c_freq->menubutton()->size()>0) o->c_freq->value(o->c_freq->menubutton()->text(0));
    }

    static void confirm_cb(Fl_Widget*, void* d) {
        SenderDialog* o=(SenderDialog*)d; std::string cur_f = o->c_freq->value() ? o->c_freq->value() : "";
        for(auto &e:o->exist) { if(clean_str(e) == clean_str(cur_f)) { fl_alert("%s", o->L.err_freq.c_str()); return; } }
        o->confirmed=true; o->hide();
    }
    Station get_result() { return {c_freq->value()?c_freq->value():"", c_bw->value()?c_bw->value():"", c_name->value()?c_name->value():"", i_url->value(), c_mode->value()==1 ? "C-QUAM" : "AM"}; }
};

// Einstellungen: dieselbe Datei und dieselben Schluessel wie in amtxgui.py
static const char* SETTINGS_FILE = "amtx_settings.json";
static const std::vector<std::string> BOOL_KEYS = {"unsigned", "remote", "fl2k_auto"};
typedef std::map<std::string, std::string> Settings;

static Settings default_settings() {
    return {{"lang","DE"}, {"bits","8"}, {"unsigned","false"}, {"rate","10"}, {"sdr_ip","127.0.0.1"}, {"sdr_port","1234"},
            {"remote","false"}, {"fl2k_auto","true"}, {"fl2k_cmd","sudo ./start_fl2k.sh"}};
}

static void load_settings(Settings& s) {
    std::ifstream f(SETTINGS_FILE); if(!f) return;
    std::stringstream ss; ss << f.rdbuf(); std::string j = ss.str();
    std::regex re("\"([a-z0-9_]+)\"\\s*:\\s*(\"((?:[^\"\\\\]|\\\\.)*)\"|true|false)");
    for(std::sregex_iterator it(j.begin(), j.end(), re), end; it != end; ++it) {
        std::string raw = (*it)[2].str();
        if(raw[0] == '"') {
            std::string in = (*it)[3].str(), out;
            for(size_t i=0;i<in.size();i++) { if(in[i]=='\\' && i+1<in.size()) i++; out += in[i]; }
            raw = out;
        }
        s[(*it)[1].str()] = raw;
    }
}

static void save_settings(const Settings& s) {
    std::ofstream f(SETTINGS_FILE); f << "{";
    const char* sep = "\n";
    for(auto const& [k,v] : s) {
        f << sep << "  \"" << k << "\": "; sep = ",\n";
        if(std::find(BOOL_KEYS.begin(), BOOL_KEYS.end(), k) != BOOL_KEYS.end()) { f << (v=="true" ? "true" : "false"); continue; }
        f << '"'; for(char ch : v) { if(ch=='"' || ch=='\\') f << '\\'; f << ch; } f << '"';
    }
    f << "\n}\n";
}

// Text fuer die Shell in einfache Anfuehrungszeichen setzen
static std::string sh_quote(const std::string& v) {
    std::string out = "'"; for(char ch : v) { if(ch=='\'') out += "'\\''"; else out += ch; } return out + "'";
}

class SettingsDialog : public Fl_Double_Window {
    Fl_Choice *c_bits, *c_rate; Fl_Check_Button *k_unsigned, *k_remote, *k_auto; Fl_Input *i_ip, *i_port, *i_cmd;
    bool confirmed = false;
    static void select(Fl_Choice* c, const std::string& v) {
        for(int i=0;i<c->size()-1;i++) if(c->text(i) && v==c->text(i)) { c->value(i); return; }
        c->add(v.c_str()); c->value(c->size()-2);
    }
public:
    bool is_confirmed() const { return confirmed; }
    SettingsDialog(const LangSet& L, Settings& s) : Fl_Double_Window(620, 350, L.set_title.c_str()) {
        set_modal();
        c_bits = new Fl_Choice(300, 10, 100, 25, L.set_bits.c_str());
        for(int b=8;b<=16;b++) c_bits->add(std::to_string(b).c_str());
        select(c_bits, s["bits"]);
        k_unsigned = new Fl_Check_Button(20, 40, 580, 25, L.set_unsigned.c_str());
        c_rate = new Fl_Choice(300, 70, 100, 25, L.set_rate.c_str());
        for(auto r : {"5","10","12.5","25"}) c_rate->add(r);
        select(c_rate, s["rate"]);
        i_ip = new Fl_Input(300, 100, 300, 25, L.set_sdrip.c_str()); i_ip->value(s["sdr_ip"].c_str());
        i_port = new Fl_Input(300, 130, 100, 25, L.set_sdrport.c_str()); i_port->value(s["sdr_port"].c_str());
        k_remote = new Fl_Check_Button(20, 160, 580, 25, L.set_remote.c_str());
        k_auto = new Fl_Check_Button(20, 190, 580, 25, L.set_fl2k_auto.c_str());
        i_cmd = new Fl_Input(300, 220, 300, 25, L.set_fl2k.c_str()); i_cmd->value(s["fl2k_cmd"].c_str());
        Fl_Box* note = new Fl_Box(20, 250, 580, 40, L.set_note.c_str()); note->align(FL_ALIGN_LEFT|FL_ALIGN_INSIDE|FL_ALIGN_WRAP);
        k_unsigned->value(s["unsigned"]=="true"); k_remote->value(s["remote"]=="true"); k_auto->value(s["fl2k_auto"]=="true");
        Fl_Button* b = new Fl_Button(220, 300, 180, 35, L.dlg_save.c_str());
        b->callback([](Fl_Widget*, void* d){ SettingsDialog* o=(SettingsDialog*)d; o->confirmed=true; o->hide(); }, this);
        end();
    }
    void store(Settings& s) {
        s["bits"] = c_bits->text(); s["rate"] = c_rate->text();
        s["unsigned"] = k_unsigned->value() ? "true" : "false";
        s["remote"] = k_remote->value() ? "true" : "false";
        s["fl2k_auto"] = k_auto->value() ? "true" : "false";
        s["sdr_ip"] = i_ip->value(); s["sdr_port"] = i_port->value(); s["fl2k_cmd"] = i_cmd->value();
    }
};

class RadioApp {
public:
    Fl_Double_Window* win; StationTable* table; StatusLight *ampel; Fl_Box *lbl_status;
    Fl_Button *btn_start, *btn_stop; Fl_Menu_Bar* menu;
    std::string current_lang = "DE"; std::map<std::string, std::string> station_db;
    Settings settings = default_settings();

    RadioApp() {
        load_settings(settings);
        if(LANGUAGES.count(settings["lang"])) current_lang = settings["lang"];
        win = new Fl_Double_Window(950, 480);
        menu = new Fl_Menu_Bar(0, 0, 950, 30);
        table = new StationTable(10, 40, 930, 350);

        // Callback für Tabelle hinzufügen (für Doppelklick)
        table->callback(table_cb, this);
        table->when(FL_WHEN_RELEASE);

        btn_start = new Fl_Button(10, 410, 230, 50); btn_start->callback(start_all_cb, this); btn_start->color(0x90ee9000);
        btn_stop = new Fl_Button(250, 410, 230, 50); btn_stop->callback(stop_all_cb, this); btn_stop->color(0xffcccb00);
        lbl_status = new Fl_Box(500, 420, 300, 30); lbl_status->align(FL_ALIGN_RIGHT|FL_ALIGN_INSIDE);
        ampel = new StatusLight(810, 420, 30, 30); ampel->color(FL_RED);
        load_stations_db(); update_ui(); win->end(); win->show();
        Fl::add_timeout(1.0, check_status, this);
    }

    //  Callback für Tabellen-Events (Doppelklick Erkennung) ---
    static void table_cb(Fl_Widget* w, void* d) {
        RadioApp* a = (RadioApp*)d;
        if (Fl::event_clicks() > 0) { // Erkennt Doppelklick
            Fl::event_clicks(0); // Klicks zurücksetzen
            int R = a->table->callback_row();
            if (R >= 0 && R < (int)a->table->data.size()) {
                a->edit_entry(R);
            }
        }
    }

    void edit_entry(int row) {
        std::vector<std::string> ex; 
        // Andere Frequenzen sammeln (außer der eigenen der aktuellen Zeile)
        for(int i=0; i<(int)table->data.size(); i++) {
            if(i != row) ex.push_back(table->data[i].freq);
        }
        
        SenderDialog dlg(LANGUAGES[current_lang], station_db, ex, &table->data[row]);
        dlg.show();
        while(dlg.shown()) Fl::wait();
        
        if(dlg.is_confirmed()){
            table->data[row] = dlg.get_result();
            // Neu sortieren
            std::sort(table->data.begin(), table->data.end(), [](const Station& a, const Station& b){
                return std::stod(clean_str(a.freq)) < std::stod(clean_str(b.freq));
            });
            table->redraw();
        }
    }

    void load_stations_db() {
        std::ifstream f("stations.db"); std::string l;
        while(std::getline(f,l)){ trim_r(l); size_t p=l.find(','); if(p!=std::string::npos) station_db[l.substr(0,p)]=l.substr(p+1); }
    }

    void update_ui() {
        LangSet& L = LANGUAGES[current_lang]; win->label(L.win_title.c_str()); 
        btn_start->label(L.btn_start.c_str()); btn_stop->label(L.btn_stop.c_str()); lbl_status->label(L.status_label.c_str());
        menu->clear();
        menu->add((L.menu_file+"/"+L.menu_load).c_str(), 0, load_csv_cb, this);
        menu->add((L.menu_file+"/"+L.menu_save).c_str(), 0, save_csv_cb, this);
        menu->add((L.menu_sender+"/"+L.menu_add).c_str(), 0, add_cb, this);
        menu->add((L.menu_sender+"/"+L.menu_del).c_str(), 0, del_cb, this);
        menu->add((LANGUAGES[current_lang].menu_mod+"/"+LANGUAGES[current_lang].menu_settings).c_str(), 0, settings_cb, this);
        const char* lc[] = {"DE", "EN", "FR", "IT", "JA"};
        for(int i=0; i<5; i++){
            menu->add(("Language/"+std::string(lc[i])).c_str(), 0, [](Fl_Widget* w, void* d){
                RadioApp* a=(RadioApp*)d; const Fl_Menu_Item* m=((Fl_Menu_Bar*)w)->mvalue();
                if(m && m->label()) { a->current_lang = m->label(); a->settings["lang"] = a->current_lang; save_settings(a->settings); a->update_ui(); }
            }, this);
        } win->redraw();
    }

    static void settings_cb(Fl_Widget*, void* d) {
        RadioApp* a=(RadioApp*)d;
        SettingsDialog dlg(LANGUAGES[a->current_lang], a->settings);
        dlg.show();
        while(dlg.shown()) Fl::wait();
        if(dlg.is_confirmed()) { dlg.store(a->settings); save_settings(a->settings); }
    }

    // Umgebungsvariablen fuer start_sender.sh (werden an xterm vererbt)
    void export_env() {
        setenv("SDR_DAC_BITS", settings["bits"].c_str(), 1);
        setenv("SDR_DAC_UNSIGNED", settings["unsigned"].c_str(), 1);
        setenv("SDR_SAMPLERATE", settings["rate"].c_str(), 1);
        setenv("SDR_IP", settings["sdr_ip"].c_str(), 1);
        setenv("SDR_PORT", settings["sdr_port"].c_str(), 1);
        setenv("SDR_REMOTE_FL2k", settings["remote"].c_str(), 1);
    }

    static void check_status(void* d) {
        RadioApp* a=(RadioApp*)d; int r = std::system("pidof fl2k_tcp >/dev/null 2>&1 || pidof socat >/dev/null 2>&1");
        int ec = WEXITSTATUS(r);
        if(r==-1) a->ampel->color(fl_rgb_color(128,128,128)); 
        else if(ec==0) a->ampel->color(fl_rgb_color(0,255,0)); 
        else a->ampel->color(FL_RED);
        a->ampel->redraw(); Fl::repeat_timeout(1.0, check_status, d);
    }

    static void add_cb(Fl_Widget*, void* d) {
        RadioApp* a=(RadioApp*)d; 
        std::vector<std::string> ex; 
        for(auto &s:a->table->data) ex.push_back(s.freq);

        SenderDialog dlg(LANGUAGES[a->current_lang], a->station_db, ex, nullptr);

        dlg.show(); 
        while(dlg.shown()) Fl::wait();

        if(dlg.is_confirmed()){ 
            a->table->data.push_back(dlg.get_result()); 
            std::sort(a->table->data.begin(), a->table->data.end(), [](const Station& a, const Station& b){
                return std::stod(clean_str(a.freq)) < std::stod(clean_str(b.freq));
            });
            a->table->rows(a->table->data.size()); a->table->redraw(); 
        }
    }

    static void del_cb(Fl_Widget*, void* d) {
        RadioApp* a=(RadioApp*)d; for(int i=0;i<a->table->rows();i++) if(a->table->row_selected(i)){ a->table->data.erase(a->table->data.begin()+i); break; }
        a->table->rows(a->table->data.size()); a->table->redraw();
    }

    static void start_all_cb(Fl_Widget*, void* d) {
        RadioApp* a=(RadioApp*)d; std::string args=""; int p=1234;
        for(auto& s:a->table->data) args += clean_str(s.freq)+" "+clean_str(s.bw)+" \""+s.url+"\" "+std::to_string(p++)+" "+(norm_mode(s.mode)=="C-QUAM" ? "CQUAM " : "AM ");
        if(args=="") return;
	std::string cmd = "xterm -T 'AM-Broadcaster' -e /bin/bash -c '/bin/bash ./start_sender.sh " + args + "|| read -r -p \"Start fehlgeschlagen - Enter zum Schliessen\"' &";
        a->export_env();
	std::system(cmd.c_str());
        if(a->settings["fl2k_auto"] == "true") {
            std::string fl = "xterm -T 'fl2k_tcp DAC Transfer' -e /bin/bash -c " + sh_quote(a->settings["fl2k_cmd"]) + " &";
            std::system(fl.c_str());
        }
    }

    static void stop_all_cb(Fl_Widget*, void* d){ std::system("/bin/bash stop_sender.sh"); }

    static void load_csv_cb(Fl_Widget*, void* d) {
        RadioApp* a=(RadioApp*)d; Fl_Native_File_Chooser fnc; fnc.type(Fl_Native_File_Chooser::BROWSE_FILE);
        fnc.filter("CSV Files (*.csv)\t*.csv"); if(fnc.show()==0){
            a->table->data.clear(); std::ifstream f(fnc.filename()); std::string l; std::getline(f,l);
            while(std::getline(f,l)){ trim_r(l); std::stringstream ss(l); std::string fq,bw,nm,ur,md; std::getline(ss,fq,';'); std::getline(ss,bw,';'); std::getline(ss,nm,';'); std::getline(ss,ur,';'); std::getline(ss,md,';');
                if(!fq.empty()) a->table->data.push_back({fq,bw,nm,ur,norm_mode(md)}); 
            } a->table->rows(a->table->data.size()); a->table->redraw();
        }
    }

    static void save_csv_cb(Fl_Widget*, void* d) {
        RadioApp* a=(RadioApp*)d; Fl_Native_File_Chooser fnc; fnc.type(Fl_Native_File_Chooser::BROWSE_SAVE_FILE);
        fnc.filter("CSV Files\t*.csv"); if(fnc.show()==0){
            std::ofstream f(fnc.filename()); f<<"Freq;BW;Name;URL;Mode\n"; 
            for(auto& s:a->table->data) f<<s.freq<<";"<<s.bw<<";"<<s.name<<";"<<s.url<<";"<<s.mode<<"\n";
        }
    }
};

int main() { RadioApp app; return Fl::run(); }
