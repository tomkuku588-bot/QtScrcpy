package org.qtscrcpy.tools;

import android.content.Context;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.Signature;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.drawable.Drawable;
import android.util.Base64;
import android.os.Build;
import android.os.Looper;
import java.io.File;
import java.io.ByteArrayOutputStream;
import java.io.PrintWriter;
import java.security.MessageDigest;
import java.util.Enumeration;
import java.util.TreeSet;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;
import org.json.JSONArray;
import org.json.JSONObject;

/** Runs once under adb shell. Only queries package metadata for the primary user. */
public final class AppCatalog {
    private static Context systemContext() throws Exception {
        if (Looper.myLooper() == null) Looper.prepareMainLooper();
        Class<?> type = Class.forName("android.app.ActivityThread");
        Object thread = type.getMethod("systemMain").invoke(null);
        return (Context)type.getMethod("getSystemContext").invoke(thread);
    }

    private static JSONObject describe(PackageManager pm, PackageInfo p) throws Exception {
        JSONObject row = new JSONObject();
        row.put("package", p.packageName);
        row.put("versionName", p.versionName);
        row.put("code", Long.toString(Build.VERSION.SDK_INT >= 28 ? p.getLongVersionCode() : p.versionCode));
        row.put("installed", p.firstInstallTime);
        row.put("updated", p.lastUpdateTime);
        ApplicationInfo a = p.applicationInfo;
        if (a == null) return row;
        row.put("system", (a.flags & (ApplicationInfo.FLAG_SYSTEM | ApplicationInfo.FLAG_UPDATED_SYSTEM_APP)) != 0);
        row.put("enabled", a.enabled);
        row.put("uid", a.uid);
        row.put("target", a.targetSdkVersion);
        if (Build.VERSION.SDK_INT >= 24) row.put("min", a.minSdkVersion);
        row.put("path", a.sourceDir);
        row.put("splits", a.splitSourceDirs == null ? 0 : a.splitSourceDirs.length);
        try {
            long size = new File(a.sourceDir).length();
            if (a.splitSourceDirs != null) {
                for (String path : a.splitSourceDirs) size += new File(path).length();
            }
            if (size > 0) row.put("bytes", size);
        } catch (RuntimeException ignored) {}
        try {
            row.put("installer", pm.getInstallerPackageName(p.packageName));
        } catch (RuntimeException ignored) {}
        // A broken resource in one package must not discard the other packages.
        try {
            CharSequence label = a.loadLabel(pm);
            if (label != null) row.put("label", label.toString());
        } catch (RuntimeException | LinkageError ignored) {}
        return row;
    }

    private static void collectAbis(String path, TreeSet<String> abis) {
        try (ZipFile file = new ZipFile(path)) {
            Enumeration<? extends ZipEntry> entries = file.entries();
            while (entries.hasMoreElements()) {
                String name = entries.nextElement().getName();
                if (name.startsWith("lib/") && name.endsWith(".so")) {
                    int end = name.indexOf('/', 4);
                    if (end > 4 && end < 50) abis.add(name.substring(4, end));
                }
            }
        } catch (Exception ignored) {}
    }

    private static JSONObject inspect(PackageManager pm, String name) throws Exception {
        int certs = Build.VERSION.SDK_INT >= 28 ? PackageManager.GET_SIGNING_CERTIFICATES : PackageManager.GET_SIGNATURES;
        PackageInfo p = pm.getPackageInfo(name, certs | PackageManager.GET_PERMISSIONS);
        JSONObject row = describe(pm, p);
        ApplicationInfo a = p.applicationInfo;
        row.put("data", a.dataDir);
        Intent launch = pm.getLaunchIntentForPackage(name);
        if (launch != null && launch.getComponent() != null)
            row.put("launcher", launch.getComponent().flattenToShortString());
        TreeSet<String> abis = new TreeSet<>();
        collectAbis(a.sourceDir, abis);
        if (a.splitSourceDirs != null)
            for (String path : a.splitSourceDirs) collectAbis(path, abis);
        row.put("abis", new JSONArray(abis));
        JSONArray permissions = new JSONArray();
        if (p.requestedPermissions != null) {
            for (int i = 0; i < p.requestedPermissions.length; ++i) {
                JSONObject item = new JSONObject().put("name", p.requestedPermissions[i]);
                if (p.requestedPermissionsFlags != null && i < p.requestedPermissionsFlags.length)
                    item.put("granted", (p.requestedPermissionsFlags[i] & PackageInfo.REQUESTED_PERMISSION_GRANTED) != 0);
                permissions.put(item);
            }
        }
        row.put("permissions", permissions);
        Signature[] signatures = Build.VERSION.SDK_INT >= 28 && p.signingInfo != null
                ? p.signingInfo.getApkContentsSigners() : p.signatures;
        JSONArray fingerprints = new JSONArray();
        if (signatures != null) {
            for (Signature sig : signatures) {
                byte[] hash = MessageDigest.getInstance("SHA-256").digest(sig.toByteArray());
                StringBuilder text = new StringBuilder();
                for (byte b : hash) text.append(String.format("%02X", b & 255));
                fingerprints.put(text.toString());
            }
        }
        row.put("certificates", fingerprints);
        return row;
    }

    private static JSONObject icon(PackageManager pm, String name) throws Exception {
        JSONObject row = new JSONObject().put("package", name);
        try {
            Drawable drawable = pm.getApplicationIcon(name);
            Bitmap bitmap = Bitmap.createBitmap(48, 48, Bitmap.Config.ARGB_8888);
            drawable.setBounds(0, 0, 48, 48);
            drawable.draw(new Canvas(bitmap));
            ByteArrayOutputStream bytes = new ByteArrayOutputStream();
            bitmap.compress(Bitmap.CompressFormat.PNG, 100, bytes);
            row.put("icon", Base64.encodeToString(bytes.toByteArray(), Base64.NO_WRAP));
            bitmap.recycle();
        } catch (Exception | LinkageError ignored) {}
        return row;
    }

    public static void main(String[] args) {
        try {
            PackageManager pm = systemContext().getPackageManager();
            PrintWriter out = new PrintWriter(System.out);
            int count = 0;
            if (args.length == 2 && args[0].equals("inspect")) {
                out.println("QSCAPP\t" + inspect(pm, args[1]));
                count = 1;
            } else if (args.length > 1 && args[0].equals("icons")) {
                for (int i = 1; i < args.length; ++i) {
                    out.println("QSCAPP\t" + icon(pm, args[i]));
                    count++;
                }
            } else {
                for (PackageInfo p : pm.getInstalledPackages(PackageManager.GET_DISABLED_COMPONENTS)) {
                    out.println("QSCAPP\t" + describe(pm, p));
                    count++;
                }
            }
            out.println("QSCEND\t" + count);
            out.flush();
            System.exit(0);
        } catch (Throwable failure) {
            System.err.println(failure);
            System.exit(1);
        }
    }
}
