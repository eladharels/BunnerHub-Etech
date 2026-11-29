package app.revanced.extension.gamehub;

import android.app.AlertDialog;
import android.content.Context;
import android.content.SharedPreferences;
import android.os.Environment;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.File;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Date;
import java.util.List;
import java.util.Locale;

/**
 * BhFilePicker — browse the phone's storage (internal and SD card) and pick a
 * file with one of the given extensions. Folders first, then matching files
 * (newest first). Opens in the folder used last time for the same kind of file.
 * Used by the Trainer tab (trainer programs, cheat tables).
 */
final class BhFilePicker {

    interface Picked {
        void file(File f);
    }

    private BhFilePicker() {}

    /**
     * @param kind remembers the last folder per kind (e.g. "trainer", "table")
     * @param exts lower-case extensions with the dot, e.g. ".exe"
     */
    static void show(Context c, String title, String kind, String[] exts, Picked picked) {
        File sd = Environment.getExternalStorageDirectory();
        SharedPreferences prefs = c.getSharedPreferences("bh_file_picker", Context.MODE_PRIVATE);
        File start = new File(prefs.getString("dir_" + kind, new File(sd, "Download").getAbsolutePath()));
        if (!start.isDirectory()) start = new File(sd, "Download");
        if (!start.isDirectory()) start = sd;

        LinearLayout root = new LinearLayout(c);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(BhUi.dp(c, 20), BhUi.dp(c, 18), BhUi.dp(c, 20), BhUi.dp(c, 12));
        FrameLayout host = BhUi.host(c, root);
        AlertDialog dialog = new AlertDialog.Builder(c).setView(host).create();

        TextView t = BhUi.text(c, 18, BhUi.WHITE, true);
        t.setText(title);
        root.addView(t);

        // Places: internal storage, Download, and each SD card / USB drive.
        LinearLayout places = BhUi.row(c);
        HorizontalScrollView placesScroll = new HorizontalScrollView(c);
        placesScroll.setHorizontalScrollBarEnabled(false);
        placesScroll.addView(places);
        root.addView(placesScroll, BhUi.below(c, 10));

        LinearLayout pathRow = BhUi.row(c);
        Button up = BhUi.button(c, "‹  Up", BhUi.SECONDARY);
        pathRow.addView(up);
        TextView path = BhUi.text(c, 13, BhUi.GREY, false);
        path.setSingleLine(true);
        path.setEllipsize(TextUtils.TruncateAt.START);
        pathRow.addView(path, BhUi.fill(c, 10));
        root.addView(pathRow, BhUi.below(c, 10));

        LinearLayout list = new LinearLayout(c);
        list.setOrientation(LinearLayout.VERTICAL);
        ScrollView scroll = new ScrollView(c);
        scroll.addView(list);
        LinearLayout.LayoutParams sl = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f);
        sl.topMargin = BhUi.dp(c, 8);
        root.addView(scroll, sl);

        LinearLayout bottom = BhUi.row(c);
        bottom.setGravity(Gravity.END | Gravity.CENTER_VERTICAL);
        TextView hint = BhUi.text(c, 12, BhUi.GREY, false);
        hint.setText("Shows folders and " + TextUtils.join(" ", exts) + " files");
        bottom.addView(hint, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        Button close = BhUi.button(c, "Cancel", BhUi.QUIET);
        BhUi.onTap(close, dialog::dismiss);
        bottom.addView(close, BhUi.next(c, 8));
        root.addView(bottom, BhUi.below(c, 8));

        File[] current = {start};
        Runnable[] open = new Runnable[1];
        open[0] = () -> {
            File dir = current[0];
            path.setText(label(c, dir));
            File parent = dir.getParentFile();
            boolean canUp = parent != null && parent.canRead() && !isRoot(c, dir);
            BhUi.enable(up, canUp);
            list.removeAllViews();
            File[] files = dir.listFiles();
            if (files == null) {
                list.addView(note(c, "Can't open this folder."));
                return;
            }
            List<File> dirs = new ArrayList<>(), matches = new ArrayList<>();
            for (File f : files) {
                if (f.getName().startsWith(".")) continue;
                if (f.isDirectory()) dirs.add(f);
                else if (matches(f, exts)) matches.add(f);
            }
            dirs.sort((a, b) -> a.getName().compareToIgnoreCase(b.getName()));
            matches.sort((a, b) -> Long.compare(b.lastModified(), a.lastModified()));
            for (File d : dirs) {
                list.addView(row(c, "📁  " + d.getName(), null, () -> {
                    current[0] = d;
                    open[0].run();
                    scroll.scrollTo(0, 0);
                }), BhUi.below(c, list.getChildCount() == 0 ? 0 : 4));
            }
            SimpleDateFormat df = new SimpleDateFormat("d MMM yyyy, HH:mm", Locale.getDefault());
            for (File f : matches) {
                list.addView(row(c, f.getName(), size(f.length()) + "  ·  " + df.format(new Date(f.lastModified())),
                        () -> {
                            prefs.edit().putString("dir_" + kind, f.getParent()).apply();
                            dialog.dismiss();
                            picked.file(f);
                        }), BhUi.below(c, list.getChildCount() == 0 ? 0 : 4));
            }
            if (dirs.isEmpty() && matches.isEmpty()) list.addView(note(c, "Nothing here."));
        };
        BhUi.onTap(up, () -> {
            File p = current[0].getParentFile();
            if (p != null) {
                current[0] = p;
                open[0].run();
            }
        });
        for (File place : places(c)) {
            Button b = BhUi.button(c, placeName(c, place), BhUi.SECONDARY);
            b.setTextSize(13);
            BhUi.onTap(b, () -> {
                current[0] = place;
                open[0].run();
            });
            places.addView(b, places.getChildCount() == 0 ? new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT) : BhUi.next(c, 8));
        }
        open[0].run();

        dialog.show();
        android.view.Window w = dialog.getWindow();
        if (w != null) {
            w.setBackgroundDrawable(BhUi.outlined(c, 0xFF161C3D, 0xFF2E3666, 16));
            android.util.DisplayMetrics dm = c.getResources().getDisplayMetrics();
            w.setLayout(Math.min(BhUi.dp(c, 680), (int) (dm.widthPixels * 0.92f)),
                    Math.min(BhUi.dp(c, 600), (int) (dm.heightPixels * 0.92f)));
        }
    }

    /** Internal storage, its Download folder, and the root of each SD card / USB drive. */
    private static List<File> places(Context c) {
        File sd = Environment.getExternalStorageDirectory();
        List<File> out = new ArrayList<>(Arrays.asList(sd, new File(sd, "Download")));
        File[] dirs = c.getExternalFilesDirs(null);
        if (dirs != null) {
            for (File d : dirs) {
                if (d == null) continue;
                // /storage/XXXX-XXXX/Android/data/<pkg>/files → /storage/XXXX-XXXX
                String p = d.getAbsolutePath();
                int i = p.indexOf("/Android/data/");
                if (i <= 0) continue;
                File vol = new File(p.substring(0, i));
                if (!vol.getAbsolutePath().equals(sd.getAbsolutePath()) && vol.canRead()) out.add(vol);
            }
        }
        return out;
    }

    private static boolean isRoot(Context c, File dir) {
        for (File p : places(c)) {
            if (p.getAbsolutePath().equals(dir.getAbsolutePath()) && !p.getName().equals("Download")) return true;
        }
        return false;
    }

    private static String placeName(Context c, File place) {
        File sd = Environment.getExternalStorageDirectory();
        if (place.getAbsolutePath().equals(sd.getAbsolutePath())) return "Internal storage";
        if (place.getName().equals("Download")) return "Download";
        return "SD card (" + place.getName() + ")";
    }

    /** "Internal storage/Download/…" instead of /storage/emulated/0/… */
    private static String label(Context c, File dir) {
        String p = dir.getAbsolutePath();
        String sd = Environment.getExternalStorageDirectory().getAbsolutePath();
        if (p.startsWith(sd)) return "Internal storage" + p.substring(sd.length());
        if (p.startsWith("/storage/")) return "SD card/" + p.substring("/storage/".length());
        return p;
    }

    private static boolean matches(File f, String[] exts) {
        String n = f.getName().toLowerCase(Locale.US);
        for (String e : exts) if (n.endsWith(e)) return true;
        return false;
    }

    private static LinearLayout row(Context c, String title, String detail, Runnable onTap) {
        LinearLayout r = BhUi.row(c);
        r.setFocusable(true);
        r.setClickable(true);
        r.setMinimumHeight(BhUi.dp(c, 48));
        r.setPadding(BhUi.dp(c, 14), BhUi.dp(c, 6), BhUi.dp(c, 14), BhUi.dp(c, 6));
        r.setBackground(BhUi.states(c, BhUi.CARD_HI, 0, 10));
        LinearLayout texts = new LinearLayout(c);
        texts.setOrientation(LinearLayout.VERTICAL);
        TextView t = BhUi.text(c, 14, BhUi.WHITE, detail != null);
        t.setText(title);
        texts.addView(t);
        if (detail != null) {
            TextView d = BhUi.text(c, 12, BhUi.GREY, false);
            d.setText(detail);
            texts.addView(d);
        }
        r.addView(texts, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        if (detail == null) {
            TextView chev = BhUi.text(c, 18, BhUi.GREY, false);
            chev.setText("›");
            r.addView(chev, BhUi.next(c, 8));
        }
        BhUi.onTap(r, onTap);
        return r;
    }

    private static TextView note(Context c, String s) {
        TextView t = BhUi.text(c, 13, BhUi.GREY, false);
        t.setText(s);
        t.setPadding(BhUi.dp(c, 4), BhUi.dp(c, 8), 0, 0);
        return t;
    }

    private static String size(long b) {
        if (b < 1024 * 1024) return Math.max(1, b / 1024) + " KB";
        return String.format(Locale.US, "%.1f MB", b / 1048576.0);
    }
}
