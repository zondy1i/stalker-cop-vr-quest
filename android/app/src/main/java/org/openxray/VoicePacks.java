package org.openxray;

import java.io.File;
import java.util.ArrayList;
import java.util.List;

enum VoicePacks {
    EN("eng","English","en-US",41704,"xenglish.db"),
    RU("rus","Русский","ru-RU",41702,"xrussian.db"),
    UK("ukr","Українська","uk-UA",41709,"xrussian.db","xukrainian.db"),
    DE("ger","Deutsch","de-DE",41706,"xgerman.db"),
    FR("fra","Français","fr-FR",41705,"xfrench.db"),
    IT("ita","Italiano","it-IT",41707,"xitalian.db"),
    ES("spa","Español","es-ES",41708,"xspanish.db"),
    PL("pol","Polski","pl-PL",1243480,"xpolish_texts.db","xrus_sounds.db","xxpolish_sounds.db");

    final String code, label, gog;
    final int depot;
    final String[] files;
    VoicePacks(String code, String label, String gog, int depot, String... files) {
        this.code=code; this.label=label; this.gog=gog; this.depot=depot; this.files=files;
    }
    boolean installed(File game) {
        for (String file : files) {
            File archive = new File(game,"localization/"+file);
            if (!archive.isFile() || !archive.canRead() || archive.length()==0) return false;
        }
        return true;
    }
    static List<VoicePacks> installedIn(File game) {
        List<VoicePacks> choices = new ArrayList<>();
        for (VoicePacks pack : values()) if (pack.installed(game)) choices.add(pack);
        return choices;
    }
    static String arguments(File game, String text, String voice, boolean russian) {
        String lang = russian ? "rus" : "eng";
        if ("cze".equals(text)) lang = text;
        for (VoicePacks p : values()) if (p.code.equals(text)) lang=p.code;
        List<VoicePacks> installed = installedIn(game);
        VoicePacks selected = installed.isEmpty() ? null : installed.get(0);
        for (VoicePacks p : installed) if (p.code.equals(lang)) selected=p;
        for (VoicePacks p : installed) if (p.code.equals(voice)) selected=p;
        return " -copvr_lang_"+lang+(selected==null ? "" : " -copvr_voice_"+selected.code);
    }
    @Override public String toString() { return label; }
}
