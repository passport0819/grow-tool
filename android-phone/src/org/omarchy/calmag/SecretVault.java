package org.omarchy.calmag;

import android.app.Application;
import android.content.Context;
import android.content.SharedPreferences;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.util.AtomicFile;
import android.util.Base64;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.channels.FileLock;
import java.nio.charset.StandardCharsets;
import java.security.KeyStore;
import java.util.Map;

import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;

// Keeps the cloud login for the Grow Tool. Each value is encrypted with
// AES-GCM under a key that lives in the Android Keystore and never leaves it;
// a file of its own in the app's private folder holds only the nonce and the
// encrypted bytes. Files, not preferences: each process keeps a copy of those,
// so the look in the background could bring back a login the app has just
// signed out of. Called from C++ (secretstore_android.cpp).
public final class SecretVault {
    private static final String KEYSTORE = "AndroidKeyStore";
    private static final String ALIAS = "calmag-login";
    // Where the values were up to 0.17.
    private static final String PREFS = "calmag_vault";

    private SecretVault() {}

    private static SecretKey key() throws Exception {
        KeyStore store = KeyStore.getInstance(KEYSTORE);
        store.load(null);
        if (store.containsAlias(ALIAS))
            return ((KeyStore.SecretKeyEntry) store.getEntry(ALIAS, null)).getSecretKey();
        KeyGenerator generator = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, KEYSTORE);
        generator.init(new KeyGenParameterSpec.Builder(ALIAS,
                KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
                .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                .setKeySize(256)
                .build());
        return generator.generateKey();
    }

    private interface Work<T> {
        T run() throws Exception;
    }

    private static File folder(Context context) {
        return new File(context.getNoBackupFilesDir(), "vault");
    }

    // One at a time, across threads (synchronized) and processes (the lock on
    // a file, which goes with the process that holds it). failed is the answer
    // when something went wrong.
    private static synchronized <T> T alone(Context context, T failed, Work<T> work) {
        folder(context).mkdirs();
        try (RandomAccessFile file = new RandomAccessFile(new File(folder(context), ".lock"), "rw");
             FileLock lock = file.getChannel().lock()) {
            return work.run();
        } catch (Exception e) {
            return failed;
        }
    }

    private static AtomicFile file(Context context, String name) {
        return new AtomicFile(new File(folder(context), name));
    }

    private static boolean store(Context context, String name, String sealed) {
        AtomicFile file = file(context, name);
        FileOutputStream out = null;
        try {
            out = file.startWrite();
            out.write(sealed.getBytes(StandardCharsets.UTF_8));
            file.finishWrite(out);
            return true;
        } catch (IOException e) {
            if (out != null)
                file.failWrite(out);
            return false;
        }
    }

    // Not the process of a look in the background.
    private static boolean isApp(Context context) {
        return context.getPackageName().equals(Application.getProcessName());
    }

    // Once, and only by the app itself: it is opened before there is ever a
    // look in the background.
    private static void moveOld(Context context) {
        if (!isApp(context))
            return;
        SharedPreferences old = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        Map<String, ?> values = old.getAll();
        if (values.isEmpty())
            return;
        for (Map.Entry<String, ?> value : values.entrySet())
            if (!file(context, value.getKey()).getBaseFile().exists() && !store(context, value.getKey(), String.valueOf(value.getValue())))
                return;   // tried again the next time
        old.edit().clear().commit();
    }

    // An empty string when nothing is stored or it cannot be read.
    public static String read(Context context, String name) {
        return alone(context, "", () -> {
            moveOld(context);
            String[] parts = new String(file(context, name).readFully(), StandardCharsets.UTF_8).split(":", 2);
            Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
            cipher.init(Cipher.DECRYPT_MODE, key(),
                    new GCMParameterSpec(128, Base64.decode(parts[0], Base64.NO_WRAP)));
            byte[] plain = cipher.doFinal(Base64.decode(parts[1], Base64.NO_WRAP));
            return new String(plain, StandardCharsets.UTF_8);
        });
    }

    public static boolean write(Context context, String name, String value) {
        return alone(context, false, () -> {
            moveOld(context);
            Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
            cipher.init(Cipher.ENCRYPT_MODE, key());   // the Keystore picks a fresh nonce
            byte[] sealed = cipher.doFinal(value.getBytes(StandardCharsets.UTF_8));
            return store(context, name, Base64.encodeToString(cipher.getIV(), Base64.NO_WRAP) + ":"
                    + Base64.encodeToString(sealed, Base64.NO_WRAP));
        });
    }

    public static boolean remove(Context context, String name) {
        return alone(context, false, () -> {
            // Not left where an earlier move failed: it would come back from there.
            boolean gone = !isApp(context)
                    || context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().remove(name).commit();
            AtomicFile file = file(context, name);
            file.delete();
            return gone && !file.getBaseFile().exists();
        });
    }
}
