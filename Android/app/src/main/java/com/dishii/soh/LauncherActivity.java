package com.dishii.soh;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.os.Build;
import android.net.Uri;
import android.os.Bundle;
import android.provider.Settings;
import android.os.Environment;
import android.text.InputType;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.hardware.input.InputManager;
import android.text.InputFilter;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.inputmethod.EditorInfo;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.text.DateFormat;
import java.util.ArrayList;
import java.util.Date;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * Pre-game launcher for TVs (and phones): Play, video presets, a GameBanana mod browser and an
 * installed-mods manager. Everything is navigable with the Fire TV remote or a gamepad.
 * Front ends that start MainActivity directly skip this screen.
 */
public class LauncherActivity extends Activity {

    // Palette (matches the flame icon)
    private static final int BG = 0xFF120D12;
    private static final int PANEL = 0xFF1E1519;
    private static final int CARD = 0xFF2A1D22;
    private static final int CARD_FOCUS = 0xFF4A2A22;
    private static final int ACCENT = 0xFFFF7A2E;
    private static final int GOLD = 0xFFFFC45C;
    private static final int TEXT = 0xFFF5EEE6;
    private static final int MUTED = 0xFFB9A9A4;
    private static final int OK_GREEN = 0xFF7BD88F;
    private static final int WARN = 0xFFFF6B5B;

    private static final int STORAGE_REQUEST = 41;

    private final ExecutorService io = Executors.newFixedThreadPool(2);
    private FrameLayout content;
    private final List<TextView> navButtons = new ArrayList<>();
    private String currentPane = "play";

    // Browse state
    private int page = 1;
    private GameBananaApi.Sort sort = GameBananaApi.Sort.MOST_DOWNLOADED;
    private GameBananaApi.Category category = null;
    private String query = null;
    private List<GameBananaApi.Category> categories = null;
    private int browseRequest = 0;
    private final List<AlertDialog> dialogs = new ArrayList<>();
    private Updater.Release latestRelease = null;
    private String updateCheckError = null;
    private boolean updateChecked = false;
    private TextView updatesNav;
    private boolean storageDeniedOnce = false;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        buildShell();
        showPane("play");
        if (!hasStorage()) requestStorage();
        else io.execute(() -> {
            ModInstaller.cleanupStaging(getCacheDir());
            CharacterImporter.installBundled(this); // Peach and any other built-in characters
            showCrashReport();
        });
        checkForUpdate();
    }

    /**
     * If the game crashed last time (SOH/logs/crash.txt, written by soh/AndroidCrashLog.cpp), shows the report
     * and the game log's last errors once, so a photo of the screen says where it crashed.
     */
    private void showCrashReport() {
        File logs = new File(Environment.getExternalStorageDirectory(), "SOH/logs");
        File crash = new File(logs, "crash.txt");
        if (!crash.isFile()) return;
        StringBuilder report = new StringBuilder();
        report.append("Build ").append(BuildConfig.VERSION_CODE - 100).append("  ")
              .append(DateFormat.getDateTimeInstance().format(new Date(crash.lastModified()))).append('\n');
        List<String> lines = readLines(crash);
        // The crash spot, then the code addresses in our library (pc / lr / unwind / stack).
        int shown = 0;
        for (String l : lines) {
            if (shown >= 34) break;
            if (l.equals("unwind:") || l.equals("stack:")) { report.append(l).append(' '); continue; }
            report.append(l.replace("libsoh.so+", "+")).append('\n');
            shown++;
        }
        List<String> errors = new ArrayList<>();
        for (String l : readLines(new File(logs, "Ship of Harkinian.log"))) {
            if (l.contains("[error]") || l.contains("[warning]") || l.contains("[critical]")) errors.add(l);
        }
        if (!errors.isEmpty()) {
            report.append("\nLast log errors:\n");
            for (String l : errors.subList(Math.max(0, errors.size() - 8), errors.size())) {
                int cut = l.indexOf("] ", l.indexOf("] ") + 2);
                report.append(cut > 0 ? l.substring(cut + 2) : l).append('\n');
            }
        }
        File shownFile = new File(logs, "crash-shown.txt");
        shownFile.delete();
        crash.renameTo(shownFile);
        ui(() -> {
            TextView body = text(report.toString(), 10, TEXT, false);
            body.setTypeface(Typeface.MONOSPACE);
            body.setPadding(dp(16), dp(8), dp(16), dp(8));
            ScrollView scroll = new ScrollView(this);
            scroll.addView(body);
            show(new AlertDialog.Builder(this)
                    .setTitle("The game crashed last time: please send a photo of this")
                    .setView(scroll)
                    .setPositiveButton("OK", null));
        });
    }

    private static List<String> readLines(File f) {
        List<String> out = new java.util.LinkedList<>();
        if (!f.isFile()) return out;
        try (java.io.BufferedReader r = new java.io.BufferedReader(new java.io.FileReader(f))) {
            String l;
            while ((l = r.readLine()) != null) {
                out.add(l);
                if (out.size() > 20000) out.remove(0);
            }
        } catch (java.io.IOException e) {
            // no report then
        }
        return out;
    }

    @Override
    protected void onDestroy() {
        watchControllers(false);
        for (AlertDialog d : dialogs) if (d.isShowing()) d.dismiss();
        dialogs.clear();
        io.shutdownNow();
        ImageLoader.reset();
        super.onDestroy();
    }

    /** Background callbacks must not touch a closed launcher (the game shares this process). */
    private boolean alive() {
        return !isFinishing() && !isDestroyed();
    }

    private void ui(Runnable r) {
        runOnUiThread(() -> { if (alive()) r.run(); });
    }

    private AlertDialog show(AlertDialog.Builder b) {
        AlertDialog d = b.create();
        if (!alive()) return d;
        dialogs.add(d);
        d.setOnDismissListener(x -> dialogs.remove(d));
        d.show();
        return d;
    }

    // =============================================================================================
    // Shell: sidebar + content
    // =============================================================================================

    private void buildShell() {
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.HORIZONTAL);
        root.setBackgroundColor(BG);

        LinearLayout side = new LinearLayout(this);
        side.setOrientation(LinearLayout.VERTICAL);
        side.setBackgroundColor(PANEL);
        side.setPadding(dp(20), dp(24), dp(20), dp(20));

        ImageView icon = new ImageView(this);
        icon.setImageResource(R.mipmap.ic_launcher);
        side.addView(icon, new LinearLayout.LayoutParams(dp(64), dp(64)));
        TextView title = text("Ship of\nHarkinian", 22, TEXT, true);
        title.setPadding(0, dp(8), 0, 0);
        side.addView(title);
        TextView sub = text("FIRE TV EDITION", 11, ACCENT, true);
        sub.setPadding(0, dp(2), 0, dp(20));
        side.addView(sub);

        addNav(side, "▶  Play", "play");
        addNav(side, "Co-op", "coop");
        addNav(side, "Video", "video");
        addNav(side, "Browse mods", "browse");
        addNav(side, "Installed mods", "installed");
        updatesNav = addNav(side, "Updates", "updates");

        View spacer = new View(this);
        side.addView(spacer, new LinearLayout.LayoutParams(1, 0, 1f));
        TextView credit = text("Mods from GameBanana.com", 11, MUTED, false);
        side.addView(credit);

        root.addView(side, new LinearLayout.LayoutParams(dp(210), ViewGroup.LayoutParams.MATCH_PARENT));

        content = new FrameLayout(this);
        content.setPadding(dp(28), dp(24), dp(28), dp(16));
        root.addView(content, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1f));
        setContentView(root);
    }

    private TextView addNav(LinearLayout side, String label, String pane) {
        TextView b = button(label, 17);
        b.setTag(pane);
        b.setOnClickListener(v -> showPane(pane));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(48));
        lp.bottomMargin = dp(8);
        side.addView(b, lp);
        navButtons.add(b);
        return b;
    }

    private void showPane(String pane) {
        currentPane = pane;
        for (TextView b : navButtons) {
            boolean sel = pane.equals(b.getTag());
            b.setTextColor(sel ? GOLD : TEXT);
            b.setTypeface(null, sel ? Typeface.BOLD : Typeface.NORMAL);
        }
        if (Updater.isNewer(latestRelease)) updatesNav.setTextColor(OK_GREEN);
        content.removeAllViews();
        switch (pane) {
            case "coop": buildCoopPane(null); break;
            case "video": buildVideoPane(); break;
            case "browse": buildBrowsePane(); break;
            case "installed": buildInstalledPane(); break;
            case "updates": buildUpdatesPane(); break;
            default: buildPlayPane(); break;
        }
    }

    @Override
    public boolean onKeyDown(int keyCode, KeyEvent event) {
        // Back from a content pane returns to Play; from Play it exits.
        if (keyCode == KeyEvent.KEYCODE_BACK && !"play".equals(currentPane)) {
            showPane("play");
            return true;
        }
        return super.onKeyDown(keyCode, event);
    }

    // =============================================================================================
    // Play
    // =============================================================================================

    private void buildPlayPane() {
        LinearLayout col = column();
        ImageView banner = new ImageView(this);
        banner.setImageResource(R.drawable.tv_banner);
        banner.setScaleType(ImageView.ScaleType.FIT_START);
        col.addView(banner, new LinearLayout.LayoutParams(dp(480), dp(270)));

        boolean running = MainActivity.sGameRunning;
        TextView play = button(running ? "▶   Resume game" : "▶   Play Ocarina of Time", 24);
        play.setTextColor(GOLD);
        play.setOnClickListener(v -> startGame());
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(dp(480), dp(72));
        lp.topMargin = dp(16);
        col.addView(play, lp);

        TextView info = text("Video: " + SohConfig.presetLabel(this) + "\nMods: …" + coopSummary(), 16, MUTED, false);
        info.setPadding(0, dp(16), 0, 0);
        col.addView(info);
        if (hasStorage()) {
            io.execute(() -> {
                int enabled = 0, total = 0;
                for (ModInstaller.InstalledMod m : ModInstaller.listInstalled()) { total++; if (m.enabled) enabled++; }
                final int e = enabled, t = total;
                String coop = coopSummary();
                ui(() -> info.setText("Video: " + SohConfig.presetLabel(this) + "\nMods: " + e + " enabled"
                        + (t > e ? " (" + (t - e) + " disabled)" : "") + coop));
            });
        }
        if (Updater.isNewer(latestRelease)) {
            TextView upd = button("⬆   Update available: " + latestRelease.title, 16);
            upd.setTextColor(OK_GREEN);
            upd.setOnClickListener(v -> showPane("updates"));
            LinearLayout.LayoutParams up = new LinearLayout.LayoutParams(dp(480), dp(52));
            up.topMargin = dp(12);
            col.addView(upd, up);
        }
        if (running) {
            TextView warn = text("The game is still running. Video and mod changes apply after you quit it "
                    + "(Enhancements menu → power button) and start again.", 14, GOLD, false);
            warn.setPadding(0, dp(10), 0, 0);
            col.addView(warn);
        }

        TextView tip = text("In game: hold Menu ≡ (or press Select on a gamepad) for the Enhancements menu.", 14, MUTED, false);
        tip.setPadding(0, dp(10), 0, 0);
        col.addView(tip);

        content.addView(scroll(col));
        play.requestFocus();
    }

    private void startGame() {
        Intent i = new Intent(this, MainActivity.class);
        i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        startActivity(i);
        finish(); // free the launcher's memory for the game
    }

    // =============================================================================================
    // Couch co-op (engine side: soh/soh/Enhancements/coop/CouchCoop.cpp)
    // =============================================================================================

    static final int COOP_PLAYERS = 2; // Player 1 and Player 2
    static final String[] TUNIC_NAMES = { "Green", "Red", "Blue", "Purple", "Yellow", "Orange", "Pink", "Teal",
                                          "White", "Black" };
    static final int[] TUNIC_COLORS = { 0x1E691B, 0xC8281E, 0x2850D2, 0x8C32B4, 0xE6C81E, 0xE6781E, 0xE65AA0,
                                        0x1EA0A0, 0xE6E6E6, 0x282828 };
    static final String[] HAIR_NAMES = { "Blond", "Brown", "Black", "White", "Red", "Blue", "Green", "Pink",
                                         "Purple" };
    static final int[] HAIR_COLORS = { 0xFFAD1B, 0x6E3C14, 0x282828, 0xF0F0F0, 0xC83C1E, 0x3C64DC, 0x3CB43C,
                                       0xF08CC8, 0x8C50C8 };
    // Same defaults as the game (CouchCoop.cpp kDefaultTunic / kDefaultHair).
    static final int[] DEFAULT_TUNIC = { 0x1E691B, 0xC8281E };
    static final int[] DEFAULT_HAIR = { 0xFFAD1B, 0x6E3C14 };

    private TextView coopControllers;
    private InputManager.InputDeviceListener coopDeviceListener;

    private static String coopKey(int player, String field) {
        return "gCoop.P" + (player + 1) + "." + field;
    }

    /** Builds the Co-op pane; focusTag (if set) is the row to focus after a rebuild. */
    private List<ModInstaller.ModelMod> coopModels = new ArrayList<>();
    private List<CharacterImporter.Character> coopCharacters = new ArrayList<>();

    private void buildCoopPane(String focusTag) {
        LinearLayout col = column();
        col.addView(header("Couch co-op",
                "2 players on this TV, one controller each. Player 1 keeps the camera, items and menus; "
                + "Player 2 fights alongside with their own items."));

        boolean on = SohConfig.getCVarInt("gCoop.Enabled", 0) == 1;

        View onRow = cycleRow("Co-op", new String[] { "Off", "On" }, new int[] { 0, 1 }, on ? 1 : 0, v -> {
            SohConfig.setCVar("gCoop.Enabled", v);
            rebuildCoop("enabled");
        });
        onRow.setTag("enabled");
        col.addView(onRow, cardParams());

        View focus = onRow;
        if (on) {
            View splitRow = cycleRow("Split screen", new String[] { "On", "Off" }, new int[] { 1, 0 },
                    SohConfig.getCVarInt("gCoop.SplitScreen", 1), v -> SohConfig.setCVar("gCoop.SplitScreen", v));
            splitRow.setTag("split");
            col.addView(splitRow, cardParams());
            col.addView(text("Split screen: Player 1 on the left, Player 2 on the right, each with their own "
                    + "camera and HUD. The game draws everything twice, so it runs a bit slower. Off: both players "
                    + "share one screen.", 13, MUTED, false));

            coopControllers = text("", 14, MUTED, false);
            coopControllers.setPadding(dp(4), dp(2), dp(4), dp(10));
            col.addView(coopControllers);
            updateCoopControllers();

            coopModels = hasStorage() ? ModInstaller.findModelMods() : new ArrayList<>();
            if (hasStorage()) CharacterImporter.installBundled(this); // in case storage was just allowed
            coopCharacters = hasStorage() ? CharacterImporter.listImported() : new ArrayList<>();
            for (int p = 0; p < COOP_PLAYERS; p++) {
                col.addView(coopPlayerSection(p));
            }
            TextView importButton = button("Import character from Download…", 16);
            importButton.setTag("importCharacter");
            importButton.setOnClickListener(v -> chooseCharacterZip());
            col.addView(importButton, cardParams());
            if (!coopCharacters.isEmpty()) {
                TextView removeButton = button("Remove an imported character…", 16);
                removeButton.setOnClickListener(v -> chooseCharacterToRemove());
                col.addView(removeButton, cardParams());
            }
            col.addView(text("Import character: put a model .zip (an .obj with its textures, e.g. from a model "
                    + "site) in the TV's Download folder, then pick it here. It's turned into a character for "
                    + "Young or Adult Link and stays on this TV only. In the game it appears once that Link has "
                    + "stood still for a moment.", 14, MUTED, false));
            col.addView(text("Peach (Mario Party model ripped by Alec Pike) comes with the app and can be "
                    + "picked for Young or Adult Link.", 14, MUTED, false));
            col.addView(text("Young Link can play as Saria, Mido or Malon: they move with all of Young Link's "
                    + "animations and use and show his sword, shield and items. MM Link and Donald Duck (play-as "
                    + "model mods) bring their own hands, swords, shields, items and masks. Classic Link (a model mod) "
                    + "can be picked for Young or Adult Link. Installed Link model "
                    + "mods are listed too, marked \"coming soon\": picking one is saved, and they'll show in a "
                    + "later update.", 14, MUTED, false));

            col.addView(text("Player 2: A jump/roll/lift · B sword · R shield · Z target · C/D-pad their own "
                    + "items · Start = their item menu (and Warp to P1). Out of hearts = down: tap A next to them "
                    + "to carry them, hold A for 3 seconds to revive. Both down = game over.",
                    14, MUTED, false));
        } else {
            col.addView(text("Turn co-op on to set up 2 players: names over their heads, tunic and hair colors.",
                    15, MUTED, false));
        }
        if (MainActivity.sGameRunning) {
            TextView warn = text("The game is still running. Co-op changes apply after you quit it and start again.",
                    14, GOLD, false);
            warn.setPadding(0, dp(10), 0, 0);
            col.addView(warn);
        }

        content.addView(scroll(col));
        if (focusTag != null) {
            View tagged = col.findViewWithTag(focusTag);
            if (tagged != null) focus = tagged;
        }
        focus.requestFocus();
        watchControllers(on);
    }

    private String coopSummary() {
        if (!hasStorage() || SohConfig.getCVarInt("gCoop.Enabled", 0) != 1) return "\nCo-op: off";
        return "\nCo-op: 2 players";
    }

    private void rebuildCoop(String focusTag) {
        content.removeAllViews();
        buildCoopPane(focusTag);
    }

    private View coopPlayerSection(int p) {
        LinearLayout section = column();
        section.setPadding(0, dp(10), 0, 0);
        TextView title = text("Player " + (p + 1), 19, GOLD, true);
        title.setPadding(dp(4), 0, 0, dp(6));
        section.addView(title);

        // Name (up to 8 characters, shown over the player's head)
        LinearLayout nameRow = card();
        nameRow.setOrientation(LinearLayout.HORIZONTAL);
        nameRow.setGravity(Gravity.CENTER_VERTICAL);
        nameRow.setTag("name" + p);
        nameRow.addView(text("Name", 17, TEXT, false),
                new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        String name = SohConfig.getCVarString(coopKey(p, "Name"), "");
        TextView nameValue = text(name.isEmpty() ? "P" + (p + 1) : name, 17, GOLD, true);
        nameRow.addView(nameValue);
        nameRow.setOnClickListener(v -> editCoopName(p, nameValue));
        section.addView(nameRow, cardParams());

        section.addView(colorRow("Tunic", TUNIC_NAMES, TUNIC_COLORS,
                SohConfig.getCVarInt(coopKey(p, "Tunic"), DEFAULT_TUNIC[p]), coopKey(p, "Tunic"),
                p == 0 ? "Player 1's color shows on the Kokiri tunic; Goron and Zora tunics keep theirs." : null),
                cardParams());
        section.addView(colorRow("Hair", HAIR_NAMES, HAIR_COLORS,
                SohConfig.getCVarInt(coopKey(p, "Hair"), DEFAULT_HAIR[p]), coopKey(p, "Hair"), null), cardParams());

        // Character models, chosen separately for Young Link and Adult Link. Young Link can be Saria,
        // Mido or Malon (characters already in the game), or MM Link, Donald Duck or Classic Link (model mods in
        // dank.o2r); Adult Link can be Classic Link. Installed Link model mods are listed too.
        section.addView(modelRow(p, "Young Link", "ChildModel",
                new String[] { "saria", "mido", "malon", "mmlink", "donald", "classic" },
                new String[] { "Saria", "Mido", "Malon", "MM Link", "Donald Duck", "Classic Link" }, false),
                cardParams());
        // The chosen character's own colors (Saria and Mido).
        String child = SohConfig.getCVarString(coopKey(p, "ChildModel"), "");
        String character = "saria".equals(child) ? "Saria" : "mido".equals(child) ? "Mido" : null;
        if (character != null) {
            int[] originals = "Saria".equals(character)
                    ? new int[] { 0x3C9628, 0x3CA03C, 0x8C5A28 }   // green hair, green outfit, brown boots
                    : new int[] { 0xE6781E, 0x3CA03C, 0x8C5A28 };  // orange hair, green outfit, brown shoes
            String[] parts = { "Hair", "Outfit", "Boots" };
            String[] labels = { character + "'s hair", character + "'s outfit",
                    character + ("Saria".equals(character) ? "'s boots" : "'s shoes") };
            for (int i = 0; i < 3; i++) {
                String cvar = "gCoop.P" + (p + 1) + "." + character + "." + parts[i];
                boolean hair = i == 0;
                section.addView(originalColorRow(labels[i], hair ? HAIR_NAMES : TUNIC_NAMES,
                        hair ? HAIR_COLORS : TUNIC_COLORS, originals[i], cvar), cardParams());
            }
        }
        section.addView(modelRow(p, "Adult Link", "AdultModel", new String[] { "classic" },
                new String[] { "Classic Link" }, true), cardParams());
        return section;
    }

    /** "Link" + built-in characters + installed model mods for that age. Saves gCoop.P<n>.<cvar>. */
    private View modelRow(int p, String label, String cvar, String[] builtinIds, String[] builtinNames, boolean adult) {
        List<String> ids = new ArrayList<>();
        List<String> names = new ArrayList<>();
        ids.add("");
        names.add("Link");
        for (int i = 0; i < builtinIds.length; i++) {
            ids.add(builtinIds[i]);
            names.add(builtinNames[i]);
        }
        for (CharacterImporter.Character c : coopCharacters) {
            ids.add("custom:" + c.id);
            names.add(c.name);
        }
        for (ModInstaller.ModelMod m : coopModels) {
            if (adult ? !m.adult : !m.child) continue;
            ids.add(m.file);
            names.add(m.name + " (mod, coming soon)");
        }
        String current = SohConfig.getCVarString(coopKey(p, cvar), "");
        int cur = Math.max(0, ids.indexOf(current));
        int[] values = new int[ids.size()];
        for (int i = 0; i < values.length; i++) values[i] = i;
        View row = cycleRow(label, names.toArray(new String[0]), values, cur, v -> {
            SohConfig.setCVar(coopKey(p, cvar), ids.get(v));
            if ("ChildModel".equals(cvar)) rebuildCoop(cvar + p); // show that character's color options
        });
        row.setTag(cvar + p);
        return row;
    }

    private void chooseCharacterZip() {
        if (!ensureStorage()) return;
        List<File> zips = CharacterImporter.findModelZips();
        if (zips.isEmpty()) {
            show(new AlertDialog.Builder(this)
                    .setTitle("No models found")
                    .setMessage("Put a model .zip with an .obj file in it in the TV's Download folder, then try "
                            + "again.")
                    .setPositiveButton("OK", null));
            return;
        }
        String[] names = new String[zips.size()];
        for (int i = 0; i < names.length; i++) names[i] = zips.get(i).getName();
        show(new AlertDialog.Builder(this)
                .setTitle("Import which model?")
                .setItems(names, (d, which) -> nameCharacter(zips.get(which))));
    }

    private void nameCharacter(File zip) {
        EditText input = new EditText(this);
        input.setSingleLine(true);
        input.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_CAP_WORDS);
        input.setFilters(new InputFilter[] { new InputFilter.LengthFilter(24) });
        input.setText(CharacterImporter.suggestName(zip));
        input.setSelection(input.getText().length());
        show(new AlertDialog.Builder(this)
                .setTitle("Character name")
                .setMessage("Shown in the Young Link and Adult Link choices.")
                .setView(input)
                .setPositiveButton("Import", (x, w) -> {
                    String name = input.getText().toString().trim();
                    importCharacter(zip, name.isEmpty() ? CharacterImporter.suggestName(zip) : name);
                })
                .setNegativeButton("Cancel", null));
    }

    private void importCharacter(File zip, String name) {
        toast("Importing " + name + "…");
        io.execute(() -> {
            try {
                CharacterImporter.importZip(zip, name);
                ui(() -> {
                    toast(name + " is ready: pick it as a player's Young Link or Adult Link.");
                    if ("coop".equals(currentPane)) rebuildCoop("importCharacter");
                });
            } catch (Exception e) {
                ui(() -> error("Couldn't import " + zip.getName(), e));
            }
        });
    }

    private void chooseCharacterToRemove() {
        if (coopCharacters.isEmpty()) return;
        String[] names = new String[coopCharacters.size()];
        for (int i = 0; i < names.length; i++) names[i] = coopCharacters.get(i).name;
        show(new AlertDialog.Builder(this)
                .setTitle("Remove which character?")
                .setItems(names, (d, which) -> {
                    CharacterImporter.delete(coopCharacters.get(which).id);
                    rebuildCoop("importCharacter");
                }));
    }

    private void editCoopName(int p, TextView value) {
        if (!ensureStorage()) return;
        EditText input = new EditText(this);
        input.setSingleLine(true);
        input.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_CAP_WORDS);
        input.setFilters(new InputFilter[] { new InputFilter.LengthFilter(8) });
        input.setImeOptions(EditorInfo.IME_ACTION_DONE);
        input.setHint("Up to 8 characters");
        input.setText(SohConfig.getCVarString(coopKey(p, "Name"), ""));
        input.setSelection(input.getText().length());
        Runnable save = () -> {
            String n = input.getText().toString().trim();
            if (n.length() > 8) n = n.substring(0, 8);
            try {
                SohConfig.setCVar(coopKey(p, "Name"), n);
                value.setText(n.isEmpty() ? "P" + (p + 1) : n);
            } catch (Exception e) {
                error("Couldn't save the name", e);
            }
        };
        AlertDialog d = show(new AlertDialog.Builder(this)
                .setTitle("Player " + (p + 1) + " name")
                .setMessage("Shown over the player's head in the game.")
                .setView(input)
                .setPositiveButton("Save", (x, w) -> save.run())
                .setNegativeButton("Cancel", null));
        input.setOnEditorActionListener((v, actionId, e) -> {
            if (actionId == EditorInfo.IME_ACTION_DONE) {
                save.run();
                d.dismiss();
                return true;
            }
            return false;
        });
        input.requestFocus();
    }

    /** A row that steps through named colors with ◀ ▶ (or Select), with a color swatch. */
    private View colorRow(String label, String[] names, int[] colors, int current, String cvar, String note) {
        LinearLayout row = card();
        LinearLayout line = new LinearLayout(this);
        line.setOrientation(LinearLayout.HORIZONTAL);
        line.setGravity(Gravity.CENTER_VERTICAL);
        line.addView(text(label, 17, TEXT, false),
                new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        View swatch = new View(this);
        GradientDrawable sw = new GradientDrawable();
        sw.setCornerRadius(dp(6));
        sw.setStroke(dp(2), 0x66FFFFFF);
        swatch.setBackground(sw);
        LinearLayout.LayoutParams swp = new LinearLayout.LayoutParams(dp(30), dp(30));
        swp.rightMargin = dp(12);
        line.addView(swatch, swp);
        TextView v = text("", 17, GOLD, true);
        line.addView(v);
        row.addView(line);
        if (note != null) row.addView(text(note, 13, MUTED, false));

        final int[] idx = { -1 };
        for (int i = 0; i < colors.length; i++) if (colors[i] == (current & 0xFFFFFF)) idx[0] = i;
        Runnable show = () -> {
            int c = idx[0] >= 0 ? colors[idx[0]] : current;
            sw.setColor(0xFF000000 | c);
            v.setText("◀  " + (idx[0] >= 0 ? names[idx[0]] : "Custom") + "  ▶");
        };
        show.run();
        IntSetter save = value -> SohConfig.setCVar(cvar, value);
        View.OnClickListener next = x -> stepColor(idx, colors, 1, show, save);
        row.setOnClickListener(next);
        row.setOnKeyListener((x, keyCode, e) -> {
            if (e.getAction() != KeyEvent.ACTION_DOWN) return false;
            if (keyCode == KeyEvent.KEYCODE_DPAD_RIGHT) { stepColor(idx, colors, 1, show, save); return true; }
            if (keyCode == KeyEvent.KEYCODE_DPAD_LEFT) { stepColor(idx, colors, -1, show, save); return true; }
            return false;
        });
        return row;
    }

    /** A color row whose first choice is "Original" (CVar -1): the character's own color. */
    private View originalColorRow(String label, String[] names, int[] colors, int original, String cvar) {
        String[] n = new String[names.length + 1];
        int[] c = new int[colors.length + 1];
        n[0] = "Original";
        c[0] = -1;
        System.arraycopy(names, 0, n, 1, names.length);
        System.arraycopy(colors, 0, c, 1, colors.length);
        int current = SohConfig.getCVarInt(cvar, -1);
        LinearLayout row = card();
        LinearLayout line = new LinearLayout(this);
        line.setOrientation(LinearLayout.HORIZONTAL);
        line.setGravity(Gravity.CENTER_VERTICAL);
        line.addView(text(label, 17, TEXT, false),
                new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        View swatch = new View(this);
        GradientDrawable sw = new GradientDrawable();
        sw.setCornerRadius(dp(6));
        sw.setStroke(dp(2), 0x66FFFFFF);
        swatch.setBackground(sw);
        LinearLayout.LayoutParams swp = new LinearLayout.LayoutParams(dp(30), dp(30));
        swp.rightMargin = dp(12);
        line.addView(swatch, swp);
        TextView v = text("", 17, GOLD, true);
        line.addView(v);
        row.addView(line);
        final int[] idx = { 0 };
        for (int i = 1; i < c.length; i++) if (c[i] == current) idx[0] = i;
        Runnable show = () -> {
            sw.setColor(0xFF000000 | (idx[0] == 0 ? original : c[idx[0]]));
            v.setText("◀  " + n[idx[0]] + "  ▶");
        };
        show.run();
        IntSetter save = value -> SohConfig.setCVar(cvar, value);
        View.OnClickListener next = x -> stepColor(idx, c, 1, show, save);
        row.setOnClickListener(next);
        row.setOnKeyListener((x, keyCode, e) -> {
            if (e.getAction() != KeyEvent.ACTION_DOWN) return false;
            if (keyCode == KeyEvent.KEYCODE_DPAD_RIGHT) { stepColor(idx, c, 1, show, save); return true; }
            if (keyCode == KeyEvent.KEYCODE_DPAD_LEFT) { stepColor(idx, c, -1, show, save); return true; }
            return false;
        });
        return row;
    }

    private void stepColor(int[] idx, int[] colors, int dir, Runnable show, IntSetter save) {
        if (!ensureStorage()) return;
        idx[0] = idx[0] < 0 ? 0 : (idx[0] + dir + colors.length) % colors.length;
        show.run();
        try {
            save.set(colors[idx[0]]);
        } catch (Exception e) {
            error("Couldn't save the color", e);
        }
    }

    /**
     * Real gamepads (analog sticks), in connection order. The TV remote is a D-pad-only device and
     * isn't counted. Mirrors IsRealGamepad in CouchCoop.cpp.
     */
    private List<InputDevice> realGamepads() {
        List<InputDevice> pads = new ArrayList<>();
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice d = InputDevice.getDevice(id);
            if (d == null || d.isVirtual()) continue;
            int s = d.getSources();
            boolean padLike = (s & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
                    || (s & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK;
            if (padLike && d.getMotionRange(MotionEvent.AXIS_X) != null && d.getMotionRange(MotionEvent.AXIS_Y) != null) {
                pads.add(d);
            }
        }
        return pads;
    }

    private void updateCoopControllers() {
        final int players = COOP_PLAYERS;
        if (coopControllers == null) return;
        List<InputDevice> pads = realGamepads();
        StringBuilder sb = new StringBuilder("Controllers: ");
        // Same rule as the game: enough gamepads → one each; otherwise Player 1 uses the remote.
        int first = pads.size() >= players ? 0 : 1;
        for (int p = 0; p < players; p++) {
            if (p > 0) sb.append("   ·   ");
            sb.append("P").append(p + 1).append(" ");
            int padIndex = p - first;
            if (p == 0 && first == 1) sb.append("TV remote");
            else if (padIndex >= 0 && padIndex < pads.size()) sb.append(pads.get(padIndex).getName());
            else sb.append("— connect a gamepad");
        }
        coopControllers.setText(sb.toString());
        coopControllers.setTextColor(pads.size() + 1 >= players ? MUTED : GOLD);
    }

    /** Keep the controller line current while the Co-op pane is open. */
    private void watchControllers(boolean on) {
        InputManager im = (InputManager) getSystemService(INPUT_SERVICE);
        if (im == null) return;
        if (coopDeviceListener != null) im.unregisterInputDeviceListener(coopDeviceListener);
        coopDeviceListener = null;
        if (!on) return;
        coopDeviceListener = new InputManager.InputDeviceListener() {
            @Override public void onInputDeviceAdded(int id) { refresh(); }
            @Override public void onInputDeviceRemoved(int id) { refresh(); }
            @Override public void onInputDeviceChanged(int id) { refresh(); }
            private void refresh() {
                if ("coop".equals(currentPane)) updateCoopControllers();
            }
        };
        im.registerInputDeviceListener(coopDeviceListener, null);
    }

    // =============================================================================================
    // Video presets
    // =============================================================================================

    private void buildVideoPane() {
        LinearLayout col = column();
        col.addView(header("Video presets", "Applied the next time the game starts."));

        String current = SohConfig.prefs(this).getString(SohConfig.PREF_VIDEO_PRESET, "");
        View first = null;
        for (SohConfig.Preset p : SohConfig.PRESETS) {
            boolean sel = p.id.equals(current);
            LinearLayout card = card();
            card.addView(text((sel ? "✓  " : "") + p.title, 19, sel ? GOLD : TEXT, true));
            card.addView(text(p.summary, 14, MUTED, false));
            card.setOnClickListener(v -> {
                if (!ensureStorage()) return;
                try {
                    SohConfig.applyPreset(this, p);
                    toast(p.title + " preset applied");
                    showPane("video");
                } catch (Exception e) {
                    error("Couldn't save the preset", e);
                }
            });
            col.addView(card, cardParams());
            if (first == null || sel) first = card;
        }

        col.addView(header("Fine-tune", null));
        int height = SohConfig.prefs(this).getInt(SohConfig.PREF_RENDER_HEIGHT, SohConfig.defaultTvRenderHeight(this));
        col.addView(cycleRow("Render resolution", new String[] { "480p", "720p", "1080p", "Native" },
                new int[] { 480, 720, 1080, 0 }, height, v -> {
                    SohConfig.prefs(this).edit().putInt(SohConfig.PREF_RENDER_HEIGHT, v)
                            .putString(SohConfig.PREF_VIDEO_PRESET, "custom").apply();
                }), cardParams());
        col.addView(settingRow("Frame rate", "InterpolationFPS",
                new String[] { "20 fps (original)", "30 fps", "60 fps" }, new int[] { 20, 30, 60 }, 20), cardParams());
        col.addView(settingRow("Texture filtering", "TextureFilter",
                new String[] { "N64 3-point", "Smooth (fastest)", "Sharp" }, new int[] { 0, 1, 2 }, 1), cardParams());
        col.addView(settingRow("N64 240p mode", "LowResMode",
                new String[] { "Off", "On" }, new int[] { 0, 1 }, 0), cardParams());

        content.addView(scroll(col));
        if (first != null) first.requestFocus();
    }

    private interface IntSetter { void set(int value) throws Exception; }

    private View settingRow(String label, String cvar, String[] names, int[] values, int fallback) {
        int cur = SohConfig.getGameSetting(cvar, fallback);
        return cycleRow(label, names, values, cur, v -> {
            SohConfig.setGameSetting(cvar, v);
            SohConfig.prefs(this).edit().putString(SohConfig.PREF_VIDEO_PRESET, "custom").apply();
        });
    }

    /** A row that cycles through values each time it's selected. */
    private View cycleRow(String label, String[] names, int[] values, int current, IntSetter setter) {
        LinearLayout row = card();
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        TextView l = text(label, 17, TEXT, false);
        row.addView(l, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        TextView v = text("", 17, GOLD, true);
        row.addView(v);
        final int[] idx = { 0 };
        for (int i = 0; i < values.length; i++) if (values[i] == current) idx[0] = i;
        v.setText("◀  " + names[idx[0]] + "  ▶");
        row.setOnClickListener(x -> step(row, v, names, values, idx, setter, 1));
        row.setOnKeyListener((x, keyCode, e) -> {
            if (e.getAction() != KeyEvent.ACTION_DOWN) return false;
            if (keyCode == KeyEvent.KEYCODE_DPAD_RIGHT) { step(row, v, names, values, idx, setter, 1); return true; }
            if (keyCode == KeyEvent.KEYCODE_DPAD_LEFT) { step(row, v, names, values, idx, setter, -1); return true; }
            return false;
        });
        return row;
    }

    private void step(View row, TextView v, String[] names, int[] values, int[] idx, IntSetter setter, int dir) {
        if (!ensureStorage()) return;
        idx[0] = (idx[0] + dir + values.length) % values.length;
        v.setText("◀  " + names[idx[0]] + "  ▶");
        try {
            setter.set(values[idx[0]]);
        } catch (Exception e) {
            error("Couldn't save the setting", e);
        }
    }

    // =============================================================================================
    // Browse GameBanana
    // =============================================================================================

    private LinearLayout browseList;
    private TextView browseStatus, pageLabel, sortButton, categoryButton, searchButton;
    private TextView prevButton, nextButton;

    private void buildBrowsePane() {
        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);

        col.addView(header("Browse GameBanana mods", "for Ship of Harkinian"));

        LinearLayout bar = new LinearLayout(this);
        bar.setOrientation(LinearLayout.HORIZONTAL);
        searchButton = button(query == null ? "Search…" : "Search: " + query, 15);
        searchButton.setOnClickListener(v -> askSearch());
        sortButton = button("Sort: " + sort.label, 15);
        sortButton.setOnClickListener(v -> {
            GameBananaApi.Sort[] all = GameBananaApi.Sort.values();
            sort = all[(sort.ordinal() + 1) % all.length];
            sortButton.setText("Sort: " + sort.label);
            query = null; searchButton.setText("Search…");
            page = 1; loadBrowse();
        });
        categoryButton = button("Category: " + (category == null ? "All" : category.name), 15);
        categoryButton.setOnClickListener(v -> pickCategory());
        bar.addView(searchButton, toolbarParams());
        bar.addView(sortButton, toolbarParams());
        bar.addView(categoryButton, toolbarParams());
        col.addView(bar);

        browseStatus = text("", 15, MUTED, false);
        browseStatus.setPadding(0, dp(8), 0, dp(4));
        col.addView(browseStatus);

        browseList = new LinearLayout(this);
        browseList.setOrientation(LinearLayout.VERTICAL);
        ScrollView sv = scroll(browseList);
        col.addView(sv, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));

        LinearLayout pager = new LinearLayout(this);
        pager.setOrientation(LinearLayout.HORIZONTAL);
        pager.setGravity(Gravity.CENTER_VERTICAL);
        pager.setPadding(0, dp(8), 0, 0);
        prevButton = button("◀  Previous", 15);
        prevButton.setOnClickListener(v -> { if (page > 1) { page--; loadBrowse(); } });
        nextButton = button("Next  ▶", 15);
        nextButton.setOnClickListener(v -> { page++; loadBrowse(); });
        pageLabel = text("", 15, MUTED, false);
        pageLabel.setGravity(Gravity.CENTER);
        pager.addView(prevButton, new LinearLayout.LayoutParams(dp(150), dp(44)));
        pager.addView(pageLabel, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        pager.addView(nextButton, new LinearLayout.LayoutParams(dp(150), dp(44)));
        col.addView(pager);

        content.addView(col);
        sortButton.requestFocus();
        loadBrowse();
    }

    private void loadBrowse() {
        final int request = ++browseRequest;
        browseStatus.setText("Loading…");
        browseList.removeAllViews();
        final int p = page;
        final String q = query;
        final GameBananaApi.Sort s = sort;
        final int cat = category == null ? 0 : category.id;
        io.execute(() -> {
            try {
                GameBananaApi.Page result = q != null ? GameBananaApi.search(q, p) : GameBananaApi.browse(p, s, cat);
                Set<Integer> installed = hasStorage() ? ModInstaller.installedIds() : new java.util.HashSet<>();
                ui(() -> { if (request == browseRequest && "browse".equals(currentPane)) showPage(result, installed); });
            } catch (Exception e) {
                ui(() -> {
                    if (request != browseRequest) return;
                    browseStatus.setText("Couldn't reach GameBanana: " + e.getMessage()
                            + "\nCheck the TV's internet connection, then try again.");
                    TextView retry = button("Try again", 16);
                    retry.setOnClickListener(v -> loadBrowse());
                    browseList.addView(retry, new LinearLayout.LayoutParams(dp(200), dp(48)));
                    retry.requestFocus();
                });
            }
        });
    }

    private void showPage(GameBananaApi.Page result, Set<Integer> installed) {
        browseList.removeAllViews();
        String what = query != null ? "Results for \"" + query + "\"" : (category == null ? "All mods" : category.name);
        browseStatus.setText(what + "  ·  " + result.total + " mods");
        pageLabel.setText("Page " + page + " of " + result.pageCount());
        prevButton.setEnabled(page > 1);
        prevButton.setAlpha(page > 1 ? 1f : 0.4f);
        boolean more = page < result.pageCount();
        nextButton.setEnabled(more);
        nextButton.setAlpha(more ? 1f : 0.4f);
        if (result.mods.isEmpty()) {
            browseList.addView(text("No mods found.", 17, MUTED, false));
            return;
        }
        View firstCard = null;
        for (GameBananaApi.ModSummary m : result.mods) {
            View card = modCard(m, installed.contains(m.id));
            browseList.addView(card, cardParams());
            if (firstCard == null) firstCard = card;
        }
        // Only pull focus into the list if the user is still in the content area (not the sidebar).
        View focused = getCurrentFocus();
        if (focused == null || isInside(focused, content)) firstCard.requestFocus();
    }

    private static boolean isInside(View v, ViewGroup parent) {
        for (android.view.ViewParent p = v.getParent(); p != null; p = p.getParent()) if (p == parent) return true;
        return false;
    }

    private View modCard(GameBananaApi.ModSummary m, boolean isInstalled) {
        LinearLayout card = card();
        card.setOrientation(LinearLayout.HORIZONTAL);
        card.setGravity(Gravity.CENTER_VERTICAL);

        ImageView thumb = new ImageView(this);
        thumb.setScaleType(ImageView.ScaleType.CENTER_CROP);
        thumb.setBackgroundColor(0xFF000000);
        ImageLoader.load(thumb, m.thumbUrl, 220);
        card.addView(thumb, new LinearLayout.LayoutParams(dp(176), dp(99)));

        LinearLayout texts = new LinearLayout(this);
        texts.setOrientation(LinearLayout.VERTICAL);
        texts.setPadding(dp(16), 0, 0, 0);
        TextView name = text(m.name, 18, TEXT, true);
        name.setMaxLines(2);
        name.setEllipsize(TextUtils.TruncateAt.END);
        texts.addView(name);
        texts.addView(text("by " + m.author + (m.category.isEmpty() ? "" : "  ·  " + m.category), 14, MUTED, false));
        String stats = "♥ " + m.likes + "   👁 " + compact(m.views) + (m.version.isEmpty() ? "" : "   v" + m.version);
        texts.addView(text(stats, 14, MUTED, false));
        if (isInstalled) texts.addView(text("✓ Installed", 14, OK_GREEN, true));
        if (m.obsolete) texts.addView(text("Marked obsolete by its author", 13, WARN, false));
        card.addView(texts, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        card.setOnClickListener(v -> openMod(m));
        return card;
    }

    private void askSearch() {
        EditText input = new EditText(this);
        input.setSingleLine(true);
        input.setInputType(InputType.TYPE_CLASS_TEXT);
        input.setImeOptions(EditorInfo.IME_ACTION_SEARCH);
        input.setHint("e.g. 3DS, Link, HD textures");
        if (query != null) input.setText(query);
        AlertDialog d = show(new AlertDialog.Builder(this)
                .setTitle("Search GameBanana")
                .setView(input)
                .setPositiveButton("Search", (x, w) -> runSearch(input.getText().toString()))
                .setNeutralButton("Clear", (x, w) -> runSearch(""))
                .setNegativeButton("Cancel", null));
        input.setOnEditorActionListener((v, actionId, e) -> {
            if (actionId == EditorInfo.IME_ACTION_SEARCH || actionId == EditorInfo.IME_ACTION_DONE) {
                d.dismiss();
                runSearch(input.getText().toString());
                return true;
            }
            return false;
        });
        input.requestFocus();
    }

    private void runSearch(String text) {
        String t = text.trim();
        query = t.isEmpty() ? null : t;
        searchButton.setText(query == null ? "Search…" : "Search: " + query);
        page = 1;
        loadBrowse();
    }

    private void pickCategory() {
        if (categories == null) {
            browseStatus.setText("Loading categories…");
            io.execute(() -> {
                try {
                    List<GameBananaApi.Category> list = GameBananaApi.categories();
                    ui(() -> { categories = list; if ("browse".equals(currentPane)) pickCategory(); });
                } catch (Exception e) {
                    ui(() -> error("Couldn't load categories", e));
                }
            });
            return;
        }
        String[] names = new String[categories.size() + 1];
        names[0] = "All categories";
        for (int i = 0; i < categories.size(); i++) {
            GameBananaApi.Category c = categories.get(i);
            names[i + 1] = c.name + (c.count > 0 ? "  (" + c.count + ")" : "");
        }
        show(new AlertDialog.Builder(this)
                .setTitle("Category")
                .setItems(names, (d, which) -> {
                    category = which == 0 ? null : categories.get(which - 1);
                    categoryButton.setText("Category: " + (category == null ? "All" : category.name));
                    query = null; searchButton.setText("Search…");
                    page = 1;
                    loadBrowse();
                }));
    }

    // ---- Mod details + install ----

    private void openMod(GameBananaApi.ModSummary m) {
        AtomicBoolean cancelled = new AtomicBoolean(false);
        AlertDialog loading = show(new AlertDialog.Builder(this).setMessage("Loading " + m.name + "…")
                .setOnCancelListener(x -> cancelled.set(true)));
        io.execute(() -> {
            try {
                GameBananaApi.ModDetails d = GameBananaApi.details(m.id);
                ui(() -> { loading.dismiss(); if (!cancelled.get()) showModDialog(m, d); });
            } catch (Exception e) {
                ui(() -> { loading.dismiss(); if (!cancelled.get()) error("Couldn't load this mod", e); });
            }
        });
    }

    private void showModDialog(GameBananaApi.ModSummary m, GameBananaApi.ModDetails d) {
        LinearLayout col = column();
        col.setPadding(dp(20), dp(16), dp(20), dp(8));
        col.setBackgroundColor(PANEL);

        ImageView img = new ImageView(this);
        img.setScaleType(ImageView.ScaleType.FIT_CENTER);
        img.setBackgroundColor(0xFF000000);
        ImageLoader.load(img, d.imageUrl != null ? d.imageUrl : m.thumbUrl, 530);
        col.addView(img, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(220)));

        TextView title = text(m.name, 22, TEXT, true);
        title.setPadding(0, dp(10), 0, 0);
        col.addView(title);
        col.addView(text("by " + m.author + "  ·  " + m.category
                + (d.version.isEmpty() ? "" : "  ·  v" + d.version)
                + "  ·  ⬇ " + compact(d.downloads) + "  ♥ " + d.likes, 14, MUTED, false));
        if (m.dateUpdated > 0) {
            col.addView(text("Updated " + DateFormat.getDateInstance(DateFormat.MEDIUM)
                    .format(new Date(m.dateUpdated * 1000L)), 13, MUTED, false));
        }
        if (!d.text.isEmpty()) {
            TextView desc = text(d.text, 14, TEXT, false);
            desc.setPadding(0, dp(10), 0, dp(6));
            col.addView(desc);
        }

        col.addView(header("Files", d.files.isEmpty() ? "This mod has no downloadable files." : null));
        AlertDialog[] dialog = new AlertDialog[1];
        View firstFile = null;
        for (GameBananaApi.ModFile f : d.files) {
            LinearLayout row = card();
            String lower = f.name.toLowerCase(Locale.ROOT);
            boolean supported = lower.endsWith(".zip") || lower.endsWith(".7z") || lower.endsWith(".rar")
                    || ModInstaller.isModArchive(lower);
            row.addView(text("⬇  " + f.name, 16, supported ? TEXT : MUTED, true));
            String meta = ModInstaller.formatSize(f.size) + "  ·  " + f.downloads + " downloads";
            if (!f.looksSafe()) meta += "  ·  ⚠ flagged by GameBanana's scan";
            else if (!supported) meta += "  ·  file type not supported here";
            row.addView(text(meta, 13, f.looksSafe() ? MUTED : WARN, false));
            if (supported && f.looksSafe()) {
                row.setOnClickListener(v -> { if (dialog[0] != null) dialog[0].dismiss(); install(m, f); });
                if (firstFile == null) firstFile = row;
            } else {
                row.setAlpha(0.6f);
            }
            col.addView(row, cardParams());
        }
        TextView open = text("More info: " + m.profileUrl, 12, MUTED, false);
        open.setPadding(0, dp(8), 0, 0);
        col.addView(open);

        dialog[0] = show(new AlertDialog.Builder(this)
                .setView(scroll(col))
                .setNegativeButton("Close", null));
        if (firstFile != null) firstFile.requestFocus();
    }

    private void install(GameBananaApi.ModSummary m, GameBananaApi.ModFile f) {
        if (!ensureStorage()) return;
        if (!ModInstaller.tryBegin()) {
            toast("Another mod is still installing.");
            return;
        }
        AtomicBoolean cancel = new AtomicBoolean(false);
        LinearLayout box = column();
        box.setPadding(dp(24), dp(20), dp(24), dp(12));
        TextView stage = text("Starting download…", 16, TEXT, false);
        ProgressBar bar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        bar.setMax(1000);
        box.addView(stage);
        box.addView(bar, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(24)));
        AlertDialog progress = show(new AlertDialog.Builder(this)
                .setTitle("Installing " + m.name)
                .setView(box)
                .setCancelable(false)
                .setNegativeButton("Cancel", (d, w) -> cancel.set(true)));
        io.execute(() -> {
            boolean handedOff = false;
            try {
                ModInstaller.Staged staged = ModInstaller.prepare(m, f, getCacheDir(), (s, done, total) -> ui(() -> {
                    if (total > 0) {
                        bar.setIndeterminate(false);
                        bar.setProgress((int) (done * 1000 / total));
                        stage.setText(s + "  " + ModInstaller.formatSize(done) + " / " + ModInstaller.formatSize(total));
                    } else {
                        bar.setIndeterminate(true);
                        stage.setText(s);
                    }
                }), cancel);
                if (cancel.get() || !alive()) {
                    ModInstaller.discard(staged);
                    return;
                }
                handedOff = true;
                ui(() -> {
                    progress.dismiss();
                    if (staged.files.size() == 1) commitInstall(staged, staged.files);
                    else chooseFiles(staged);
                });
            } catch (ModInstaller.CancelledException e) {
                ui(() -> toast("Install cancelled"));
            } catch (Throwable e) { // includes library Errors, which must not take the game down
                ui(() -> { progress.dismiss(); error("Couldn't install " + m.name, e); });
            } finally {
                if (!handedOff) {
                    ModInstaller.end();
                    ui(progress::dismiss);
                }
            }
        });
    }

    /** "Pick a variant" packs: let the user choose which mod files to keep (all are selected). */
    private void chooseFiles(ModInstaller.Staged staged) {
        String[] labels = new String[staged.files.size()];
        boolean[] checked = new boolean[labels.length];
        for (int i = 0; i < labels.length; i++) {
            ModInstaller.StagedFile sf = staged.files.get(i);
            labels[i] = sf.file.getName() + "\n" + sf.label;
            checked[i] = true;
        }
        final boolean[] done = { false };
        AlertDialog d = show(new AlertDialog.Builder(this)
                .setTitle("This download has " + labels.length + " mod files")
                .setMultiChoiceItems(labels, checked, (x, which, isChecked) -> checked[which] = isChecked)
                .setPositiveButton("Install selected", (x, w) -> {
                    done[0] = true;
                    List<ModInstaller.StagedFile> keep = new ArrayList<>();
                    for (int i = 0; i < checked.length; i++) if (checked[i]) keep.add(staged.files.get(i));
                    if (keep.isEmpty()) {
                        ModInstaller.discard(staged);
                        ModInstaller.end();
                        toast("Nothing selected; install cancelled");
                    } else {
                        commitInstall(staged, keep);
                    }
                })
                .setNegativeButton("Cancel", (x, w) -> { }));
        d.setOnDismissListener(x -> {
            dialogs.remove(d);
            if (!done[0]) {
                ModInstaller.discard(staged);
                ModInstaller.end();
            }
        });
    }

    private static void collectFiles(File f, List<File> out) {
        if (f.isFile()) { out.add(f); return; }
        File[] children = f.listFiles();
        if (children != null) for (File c : children) collectFiles(c, out);
    }

    private void commitInstall(ModInstaller.Staged staged, List<ModInstaller.StagedFile> keep) {
        io.execute(() -> {
            try {
                File where = ModInstaller.commit(staged, keep);
                int n = keep.size();
                // Most SoH model/texture mods replace "alternate assets", which stay hidden unless the
                // game's Use Alternate Assets setting is on (on PC it's toggled with Tab; a TV has no Tab).
                java.util.List<File> installedFiles = new java.util.ArrayList<>();
                collectFiles(where, installedFiles);
                boolean turnedOnAlt = false;
                if (ModInstaller.usesAltAssets(installedFiles) && SohConfig.getGameSetting("AltAssets", 0) != 1) {
                    SohConfig.setGameSetting("AltAssets", 1);
                    turnedOnAlt = true;
                }
                final boolean altNote = turnedOnAlt;
                ui(() -> show(new AlertDialog.Builder(this)
                        .setTitle("Installed")
                        .setMessage(staged.mod.name + " is installed (" + n + " mod file" + (n == 1 ? "" : "s")
                                + ", in mods/" + where.getName() + "). It loads the next time the game starts."
                                + (altNote ? "\n\nThis mod uses alternate assets, so Use Alternate Assets has been "
                                        + "turned on for you." : ""))
                        .setPositiveButton("OK", (x, w) -> { if ("browse".equals(currentPane)) loadBrowse(); })));
            } catch (Throwable e) {
                ui(() -> error("Couldn't install " + staged.mod.name, e));
            } finally {
                ModInstaller.end();
            }
        });
    }

    // =============================================================================================
    // Updates
    // =============================================================================================

    private void checkForUpdate() {
        io.execute(() -> {
            Updater.Release r = null;
            String err = null;
            try {
                r = Updater.latest();
            } catch (Exception e) {
                err = e.getMessage() != null ? e.getMessage() : e.toString();
            }
            final Updater.Release found = r;
            final String error = err;
            ui(() -> {
                latestRelease = found;
                updateCheckError = error;
                updateChecked = true;
                if (Updater.isNewer(found)) {
                    updatesNav.setText("Updates  ●");
                    updatesNav.setTextColor(OK_GREEN);
                }
                if ("updates".equals(currentPane) || ("play".equals(currentPane) && Updater.isNewer(found))) {
                    View focused = getCurrentFocus();
                    showPane(currentPane);
                    if (focused != null && !isInside(focused, content)) focused.requestFocus();
                }
            });
        });
    }

    private void buildUpdatesPane() {
        LinearLayout col = column();
        col.addView(header("Updates", "New Fire TV builds install over this one and keep your settings, saves and mods."));
        col.addView(text("Installed: build " + (BuildConfig.VERSION_CODE - 100) + "  (" + BuildConfig.VERSION_NAME + ")",
                16, TEXT, false));

        TextView action;
        if (!updateChecked) {
            col.addView(text("Checking GitHub…", 16, MUTED, false));
            action = null;
        } else if (updateCheckError != null) {
            col.addView(text("Couldn't check for updates: " + updateCheckError, 15, WARN, false));
            action = button("Check again", 16);
            action.setOnClickListener(v -> { updateChecked = false; showPane("updates"); checkForUpdate(); });
        } else if (Updater.isNewer(latestRelease)) {
            TextView t = text("Available: " + latestRelease.title + "  ·  " + ModInstaller.formatSize(latestRelease.apkSize),
                    18, OK_GREEN, true);
            t.setPadding(0, dp(10), 0, dp(6));
            col.addView(t);
            if (!latestRelease.notes.isEmpty()) {
                TextView notes = text(latestRelease.notes, 14, MUTED, false);
                notes.setPadding(0, 0, 0, dp(10));
                col.addView(notes);
            }
            action = button("⬆   Download and install", 18);
            action.setTextColor(OK_GREEN);
            action.setOnClickListener(v -> startUpdate(latestRelease));
        } else {
            col.addView(text(latestRelease == null
                    ? "No published builds found yet."
                    : "You're up to date.", 16, MUTED, false));
            action = button("Check again", 16);
            action.setOnClickListener(v -> { updateChecked = false; showPane("updates"); checkForUpdate(); });
        }
        if (action != null) {
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(dp(360), dp(56));
            lp.topMargin = dp(12);
            col.addView(action, lp);
        }
        content.addView(scroll(col));
        if (action != null) action.requestFocus();
    }

    private void startUpdate(Updater.Release r) {
        if (!Updater.canInstall(this)) {
            show(new AlertDialog.Builder(this)
                    .setTitle("Allow installing updates")
                    .setMessage("Fire OS needs a one-time OK before this app can install its own updates.\n\n"
                            + "On the next screen, turn on Ship of Harkinian. If no screen opens, go to Settings → "
                            + "My Fire TV → Developer options → Install unknown apps → Ship of Harkinian → On.\n\n"
                            + "Then press Back and choose Download and install again.")
                    .setPositiveButton("Open settings", (d, w) -> {
                        try { startActivity(Updater.unknownSourcesSettings(this)); }
                        catch (Exception e) { toast("Open Settings → My Fire TV → Developer options → Install unknown apps."); }
                    })
                    .setNegativeButton("Cancel", null));
            return;
        }
        AtomicBoolean cancel = new AtomicBoolean(false);
        LinearLayout box = column();
        box.setPadding(dp(24), dp(20), dp(24), dp(12));
        TextView stage = text("Starting download…", 16, TEXT, false);
        ProgressBar bar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        bar.setMax(1000);
        box.addView(stage);
        box.addView(bar, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(24)));
        AlertDialog progress = show(new AlertDialog.Builder(this)
                .setTitle("Updating to " + r.title)
                .setView(box)
                .setCancelable(false)
                .setNegativeButton("Cancel", (d, w) -> cancel.set(true)));
        io.execute(() -> {
            try {
                File apk = Updater.download(this, r, (s, done, total) -> ui(() -> {
                    if (total > 0) {
                        bar.setProgress((int) (done * 1000 / total));
                        stage.setText(s + "  " + ModInstaller.formatSize(done) + " / " + ModInstaller.formatSize(total));
                    } else {
                        stage.setText(s);
                    }
                }), cancel);
                ui(() -> stage.setText("Starting the installer…"));
                Updater.install(this, apk);
                ui(progress::dismiss); // Fire OS now shows its install screen
            } catch (ModInstaller.CancelledException e) {
                ui(() -> toast("Update cancelled"));
            } catch (Throwable e) {
                ui(() -> { progress.dismiss(); error("Couldn't update", e); });
            }
        });
    }

    // =============================================================================================
    // Installed mods
    // =============================================================================================

    private void buildInstalledPane() {
        LinearLayout col = column();
        col.addView(header("Installed mods",
                "Mods load in alphabetical order; later ones override earlier ones. Changes apply the next time the game starts."));
        if (!hasStorage()) {
            col.addView(text("Allow storage access to manage mods.", 16, WARN, false));
            TextView grant = button("Allow storage access", 16);
            grant.setOnClickListener(v -> requestStorage());
            col.addView(grant, new LinearLayout.LayoutParams(dp(280), dp(48)));
            content.addView(scroll(col));
            grant.requestFocus();
            return;
        }
        // The game hides model/texture mods unless Use Alternate Assets is on (Tab on PC; no Tab on a TV).
        View altRow = cycleRow("Use alternate assets (needed by most model/texture mods)",
                new String[] { "Off", "On" }, new int[] { 0, 1 }, SohConfig.getGameSetting("AltAssets", 0),
                v -> SohConfig.setGameSetting("AltAssets", v));
        col.addView(altRow, cardParams());

        List<ModInstaller.InstalledMod> mods = ModInstaller.listInstalled();
        if (mods.isEmpty()) {
            col.addView(text("No mods installed yet. Find some under Browse mods, or copy .otr/.o2r files "
                    + "into the SOH/mods folder.", 16, MUTED, false));
            TextView go = button("Browse mods", 16);
            go.setOnClickListener(v -> showPane("browse"));
            col.addView(go, new LinearLayout.LayoutParams(dp(220), dp(48)));
            content.addView(scroll(col));
            go.requestFocus();
            return;
        }
        View first = null;
        for (ModInstaller.InstalledMod m : mods) {
            LinearLayout row = new LinearLayout(this);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setPadding(dp(14), dp(10), dp(14), dp(10));
            row.setBackgroundColor(CARD);

            LinearLayout texts = new LinearLayout(this);
            texts.setOrientation(LinearLayout.VERTICAL);
            texts.addView(text(m.name, 17, m.enabled ? TEXT : MUTED, true));
            texts.addView(text(ModInstaller.formatSize(m.sizeBytes)
                    + (m.version.isEmpty() ? "" : "  ·  v" + m.version)
                    + (m.gameBananaId != 0 ? "  ·  GameBanana" : "  ·  added by hand"), 13, MUTED, false));
            row.addView(texts, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

            TextView toggle = button(m.enabled ? "✓ Enabled" : "Disabled", 15);
            toggle.setTextColor(m.enabled ? OK_GREEN : MUTED);
            toggle.setOnClickListener(v -> {
                try {
                    ModInstaller.setEnabled(m, !m.enabled);
                    showPane("installed");
                } catch (Exception e) {
                    error("Couldn't change " + m.name, e);
                }
            });
            row.addView(toggle, new LinearLayout.LayoutParams(dp(140), dp(44)));

            TextView remove = button("Remove", 15);
            remove.setOnClickListener(v -> show(new AlertDialog.Builder(this)
                    .setTitle("Remove " + m.name + "?")
                    .setMessage("This deletes the mod's files from the TV.")
                    .setPositiveButton("Remove", (d, w) -> {
                        try { ModInstaller.delete(m); showPane("installed"); }
                        catch (Exception e) { error("Couldn't remove " + m.name, e); }
                    })
                    .setNegativeButton("Cancel", null)));
            LinearLayout.LayoutParams rp = new LinearLayout.LayoutParams(dp(110), dp(44));
            rp.leftMargin = dp(8);
            row.addView(remove, rp);

            col.addView(row, cardParams());
            if (first == null) first = toggle;
        }
        content.addView(scroll(col));
        if (first != null) first.requestFocus();
    }

    // =============================================================================================
    // Storage permission (same model as MainActivity: legacy storage on Fire OS 7/8)
    // =============================================================================================

    private boolean hasStorage() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R && Environment.isExternalStorageManager()) return true;
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.M) return true;
        return checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED;
    }

    private boolean ensureStorage() {
        if (hasStorage()) {
            ModInstaller.modsDir().mkdirs();
            return true;
        }
        requestStorage();
        return false;
    }

    private void requestStorage() {
        if (storageDeniedOnce && Build.VERSION.SDK_INT >= Build.VERSION_CODES.M
                && !shouldShowRequestPermissionRationale(Manifest.permission.WRITE_EXTERNAL_STORAGE)) {
            // "Don't ask again" was chosen: the prompt won't appear, so open the app's settings page.
            try {
                startActivity(new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                        Uri.parse("package:" + getPackageName())));
                toast("Turn on Storage under Permissions, then come back.");
            } catch (Exception e) {
                toast("Allow storage for this app in Settings → Applications.");
            }
            return;
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.M) {
            requestPermissions(new String[] { Manifest.permission.READ_EXTERNAL_STORAGE,
                    Manifest.permission.WRITE_EXTERNAL_STORAGE }, STORAGE_REQUEST);
        }
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode == STORAGE_REQUEST) {
            if (!hasStorage()) {
                storageDeniedOnce = true;
                toast("Storage access is needed for mods and settings.");
            }
            showPane(currentPane);
        }
    }

    // =============================================================================================
    // Small UI helpers
    // =============================================================================================

    private int dp(int v) {
        return (int) TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, getResources().getDisplayMetrics());
    }

    private TextView text(String s, int sp, int color, boolean bold) {
        TextView t = new TextView(this);
        t.setText(s);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        t.setTextColor(color);
        if (bold) t.setTypeface(null, Typeface.BOLD);
        return t;
    }

    /** Focusable button with a visible focus state for the remote. */
    private TextView button(String label, int sp) {
        TextView b = text(label, sp, TEXT, false);
        b.setGravity(Gravity.CENTER);
        b.setFocusable(true);
        b.setClickable(true);
        b.setPadding(dp(14), dp(6), dp(14), dp(6));
        b.setBackground(focusBackground(CARD));
        return b;
    }

    private LinearLayout card() {
        LinearLayout c = new LinearLayout(this);
        c.setOrientation(LinearLayout.VERTICAL);
        c.setFocusable(true);
        c.setClickable(true);
        c.setPadding(dp(14), dp(10), dp(14), dp(10));
        c.setBackground(focusBackground(CARD));
        return c;
    }

    private Drawable focusBackground(int normal) {
        GradientDrawable n = new GradientDrawable();
        n.setColor(normal);
        n.setCornerRadius(dp(8));
        GradientDrawable f = new GradientDrawable();
        f.setColor(CARD_FOCUS);
        f.setCornerRadius(dp(8));
        f.setStroke(dp(3), ACCENT);
        StateListDrawable s = new StateListDrawable();
        s.addState(new int[] { android.R.attr.state_focused }, f);
        s.addState(new int[] { android.R.attr.state_pressed }, f);
        s.addState(new int[] {}, n);
        return s;
    }

    private LinearLayout column() {
        LinearLayout c = new LinearLayout(this);
        c.setOrientation(LinearLayout.VERTICAL);
        return c;
    }

    private ScrollView scroll(View child) {
        ScrollView s = new ScrollView(this);
        s.setFillViewport(true);
        s.addView(child);
        return s;
    }

    private View header(String title, String subtitle) {
        LinearLayout h = column();
        h.setPadding(0, dp(8), 0, dp(10));
        h.addView(text(title, 24, TEXT, true));
        if (subtitle != null) h.addView(text(subtitle, 14, ACCENT, false));
        return h;
    }

    private LinearLayout.LayoutParams cardParams() {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.bottomMargin = dp(8);
        return lp;
    }

    private LinearLayout.LayoutParams toolbarParams() {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, dp(46), 1f);
        lp.rightMargin = dp(8);
        return lp;
    }

    private static String compact(long n) {
        if (n >= 1_000_000) return String.format(Locale.ROOT, "%.1fM", n / 1_000_000.0);
        if (n >= 1_000) return String.format(Locale.ROOT, "%.1fK", n / 1_000.0);
        return String.valueOf(n);
    }

    private void toast(String s) {
        Toast.makeText(this, s, Toast.LENGTH_SHORT).show();
    }

    private void error(String title, Throwable e) {
        if (!alive()) return;
        show(new AlertDialog.Builder(this)
                .setTitle(title)
                .setMessage(e.getMessage() != null ? e.getMessage() : e.toString())
                .setPositiveButton("OK", null));
    }
}
