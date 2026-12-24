package io.github.qilin1066.avf;

import android.content.Context;
import android.content.res.Configuration;
import java.util.Locale;

// A message the code finished in English, in the player's language (Phrases, by res/values*/strings.xml).
final class Words {
    private Words() {}

    static String say(Context context, String text) {
        Configuration plain = new Configuration(context.getResources().getConfiguration());
        plain.setLocale(Locale.ENGLISH);
        String[] english = context.createConfigurationContext(plain).getResources().getStringArray(R.array.phrases);
        return Phrases.say(text, english, context.getResources().getStringArray(R.array.phrases));
    }
}
