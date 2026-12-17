package io.picotrackers.motionbridge;

import android.content.Context;
import android.content.res.Configuration;
import android.os.LocaleList;

import java.util.Locale;

final class AppLanguage {
    private static final String[] TAGS = {"", "en", "zh-CN"};

    private AppLanguage() {}

    static int selection(Context context) {
        String stored = context.getSharedPreferences("appearance", Context.MODE_PRIVATE)
                .getString("language", "");
        for (int i = 0; i < TAGS.length; ++i) if (TAGS[i].equals(stored)) return i;
        return 0;
    }

    static void save(Context context, int selection) {
        context.getSharedPreferences("appearance", Context.MODE_PRIVATE).edit()
                .putString("language", TAGS[selection]).apply();
    }

    static Context localize(Context context) {
        int selection = selection(context);
        if (selection == 0) return context;
        Configuration override = new Configuration(context.getResources().getConfiguration());
        override.setLocales(new LocaleList(Locale.forLanguageTag(TAGS[selection])));
        return context.createConfigurationContext(override);
    }
}
