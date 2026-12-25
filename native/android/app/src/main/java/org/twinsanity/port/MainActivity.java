package org.twinsanity.port;

import android.os.Bundle;
import android.util.Log;

import org.libsdl.app.SDLActivity;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

// The app's activity: SDL's SDLActivity loads SDL3 and the game's native library (libtwinsanity.so) and calls SDL_main in
// src/platform/native/entry.cpp. The UI's fonts (native/third_party/fonts, packaged as APK assets) are copied to the app's files
// folder before SDL starts: src/platform/native/ui/overlay.cpp reads them from there (assets aren't files)
public class MainActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] { "SDL3", "twinsanity" };
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        copyFonts();
        super.onCreate(savedInstanceState);
    }

    private void copyFonts() {
        File folder = new File(getFilesDir(), "fonts");
        if (!folder.isDirectory() && !folder.mkdirs()) {
            Log.w("Twinsanity", "the fonts folder couldn't be made: " + folder);
            return;
        }

        String[] names = { "LuckiestGuy-Regular.ttf", "Fredoka-SemiBold.ttf", "Fredoka-Bold.ttf" };
        for (String name : names) {
            File target = new File(folder, name);
            try (InputStream in = getAssets().open(name); OutputStream out = new FileOutputStream(target)) {
                byte[] buffer = new byte[16384];
                for (int read; (read = in.read(buffer)) > 0; ) {
                    out.write(buffer, 0, read);
                }
            } catch (Exception error) {
                Log.w("Twinsanity", "font " + name + " wasn't copied: " + error);
            }
        }
    }
}
