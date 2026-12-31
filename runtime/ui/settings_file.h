#pragma once

// persistent settings: system language (1 English, 3 Spanish, as on PSP; French is not offered), fullscreen and fit
static int language = 1, saved_fullscreen = 0;
static std::string voice_id;   // voice language chosen in the game's audio page (voice pack mod id, "" = English)
void psp_voice_want(const std::string& id);
extern int snd_3d;

static const char* settings_path() {
    const char* e = getenv("TTT_SETTINGS");
    return e && *e ? e : "settings.cfg";
}

static void settings_save() {
    FILE* f = fopen(settings_path(), "w");
    if (!f) return;
    fprintf(f, "language %d\nfullscreen %d\nfit %d\nsound_3d %d\ncenter_window %d\n", language, completa ? 1 : 0, modo_vista(), snd_3d, window_centered ? 1 : 0);
    if (!voice_id.empty()) fprintf(f, "voices %s\n", voice_id.c_str());
    fclose(f);
}

static void settings_load() {
    int fit = -1;
    FILE* f = fopen(settings_path(), "r");
    bool migrated = false;
    if (!f && !getenv("TTT_SETTINGS") && (f = fopen("ajustes.cfg", "r"))) migrated = true;
    if (f) {
        char l[128], vs[100];
        int v;
        while (fgets(l, sizeof(l), f)) {
            if (sscanf(l, "voices %99s", vs) == 1) { voice_id = vs; continue; }
            if ((sscanf(l, "language %d", &v) == 1 || sscanf(l, "idioma %d", &v) == 1) && v >= 1 && v <= 3) language = v;
            else if (sscanf(l, "fullscreen %d", &v) == 1 || sscanf(l, "pantalla_completa %d", &v) == 1) saved_fullscreen = v != 0;
            else if (sscanf(l, "center_window %d", &v) == 1) window_centered = v != 0;
            else if ((sscanf(l, "fit %d", &v) == 1 || sscanf(l, "encaje %d", &v) == 1) && v >= 0 && v <= 2) fit = v;
            else if ((sscanf(l, "sound_3d %d", &v) == 1 || sscanf(l, "sonido_3d %d", &v) == 1) && v >= 0 && v <= 2 && !getenv("TTT_SFX_3D")) snd_3d = v;
        }
        fclose(f);
    }
    const char* e = getenv("TTT_LANGUAGE");
    if (e && *e) {
        if (!strcmp(e, "en")) language = 1;
        else if (!strcmp(e, "es")) language = 3;
        else if (atoi(e) == 1 || atoi(e) == 3) language = atoi(e);
    }
    if (language != 3) language = 1;
    if (fit >= 0 && !getenv("TTT_FIT")) vista_var = fit;
    psp_voice_want(voice_id);
    static const char* label[4] = {"", "ingles", "ingles", "espanol"};
    printf("settings: idioma %s, pantalla completa %d, encaje %d, sonido 3d %d\n", label[language], saved_fullscreen, modo_vista(), snd_3d);
    if (migrated) { settings_save(); remove("ajustes.cfg"); }
}

void psp_voice_store(const std::string& id) { voice_id = id; psp_voice_want(id); settings_save(); }
