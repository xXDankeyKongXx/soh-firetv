package com.dishii.soh;

import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.os.Environment;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Enumeration;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

/**
 * Turns a 3D model (.obj + .mtl + textures, usually a .zip from a model site) into a co-op
 * character file the game can put on Link's skeleton (SOH/coop_characters/<id>.cpsk).
 *
 * The model is cut into pieces that follow Link's joints (head, torso, arms, waist/skirt, legs,
 * feet) by where each triangle sits on the body. The model should stand upright (Y up) and face
 * +Z, the usual export from Blender for game rips. Textures become 64x64 tiles the N64 renderer
 * can load. Everything stays on this device: nothing is uploaded or added to the app.
 *
 * File format (little endian unless noted):
 *   "CPSK" u32 version(1)  u16 nameLength  name(UTF-8)
 *   u16 tileCount, then per tile 64*64 RGBA5551 pixels (big endian, like N64 textures)
 *   u16 groupCount, then per group:
 *     u8 limb (PLAYER_LIMB_*), u8 tile, u16 vertexCount, u16 triangleCount,
 *     vertices: x, y, z (body height = 1, feet at y=0, facing +Z), s, t (0..1 in the tile),
 *               nx, ny, nz (floats), then triangles: 3 x u16
 */
final class CharacterImporter {
    static final int TILE = 64;
    static final int ATLAS = 256; // each texture is fit into 256x256, then cut into 4x4 tiles

    // PLAYER_LIMB_* (include/z64player.h)
    static final int WAIST = 2, R_THIGH = 4, R_SHIN = 5, R_FOOT = 6, L_THIGH = 7, L_SHIN = 8, L_FOOT = 9,
            HEAD = 11, L_SHOULDER = 14, L_FOREARM = 15, R_SHOULDER = 17, R_FOREARM = 18, TORSO = 21;

    static File charactersDir() { return new File(SohConfig.sohRoot(), "coop_characters"); }

    static final class Character {
        String id;   // file name without .cpsk; the co-op setting stores "custom:<id>"
        String name;
    }

    /** Characters already imported. */
    static List<Character> listImported() {
        List<Character> out = new ArrayList<>();
        File[] files = charactersDir().listFiles();
        if (files == null) return out;
        java.util.Arrays.sort(files);
        for (File f : files) {
            if (!f.getName().endsWith(".cpsk")) continue;
            Character c = new Character();
            c.id = f.getName().substring(0, f.getName().length() - 5);
            c.name = readName(f, c.id);
            out.add(c);
        }
        return out;
    }

    private static String readName(File f, String fallback) {
        try (InputStream in = new java.io.FileInputStream(f)) {
            byte[] head = new byte[10];
            if (in.read(head) != 10) return fallback;
            ByteBuffer b = ByteBuffer.wrap(head).order(ByteOrder.LITTLE_ENDIAN);
            b.position(8);
            int len = b.getShort() & 0xFFFF;
            byte[] name = new byte[Math.min(len, 64)];
            if (in.read(name) != name.length) return fallback;
            return new String(name, StandardCharsets.UTF_8);
        } catch (IOException e) {
            return fallback;
        }
    }

    /** .zip files in Download that contain an .obj model. */
    static List<File> findModelZips() {
        List<File> out = new ArrayList<>();
        File dl = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS);
        File[] files = dl.listFiles();
        if (files == null) return out;
        java.util.Arrays.sort(files);
        for (File f : files) {
            if (!f.getName().toLowerCase(Locale.ROOT).endsWith(".zip")) continue;
            try (ZipFile z = new ZipFile(f)) {
                Enumeration<? extends ZipEntry> e = z.entries();
                while (e.hasMoreElements()) {
                    if (e.nextElement().getName().toLowerCase(Locale.ROOT).endsWith(".obj")) {
                        out.add(f);
                        break;
                    }
                }
            } catch (IOException | RuntimeException ignored) { }
        }
        return out;
    }

    /** Makes a readable name from a download like "Nintendo_64_-_Mario_Party_-_Playable_Characters_-_Peach.zip". */
    static String suggestName(File zip) {
        String n = zip.getName().replaceAll("(?i)\\.zip$", "").replace('_', ' ').trim();
        int dash = n.lastIndexOf(" - ");
        if (dash >= 0) n = n.substring(dash + 3);
        return n.isEmpty() ? "Character" : n;
    }

    // ---- Import ------------------------------------------------------------------------------

    private static final class Tri {
        int[] v = new int[3], t = new int[3];
        String mat;
    }

    /** Converts the model in `zip` and saves it as a character. Returns its id. */
    static String importZip(File zip, String name) throws IOException {
        Map<String, byte[]> files = new HashMap<>();
        String objPath = null;
        try (ZipFile z = new ZipFile(zip)) {
            Enumeration<? extends ZipEntry> e = z.entries();
            while (e.hasMoreElements()) {
                ZipEntry ze = e.nextElement();
                if (ze.isDirectory() || ze.getSize() > 64L * 1024 * 1024) continue;
                String key = ze.getName().replace('\\', '/');
                try (InputStream in = z.getInputStream(ze)) {
                    files.put(key, readAll(in));
                }
                if (key.toLowerCase(Locale.ROOT).endsWith(".obj") && objPath == null) objPath = key;
            }
        }
        if (objPath == null) throw new IOException("No .obj model in " + zip.getName());
        String dir = objPath.contains("/") ? objPath.substring(0, objPath.lastIndexOf('/') + 1) : "";

        // Parse the model.
        List<float[]> pos = new ArrayList<>(), uv = new ArrayList<>();
        List<Tri> tris = new ArrayList<>();
        Map<String, String> matTexture = new HashMap<>();
        Map<String, int[]> matColor = new HashMap<>();
        String mat = "";
        for (String line : new String(files.get(objPath), StandardCharsets.UTF_8).split("\r?\n")) {
            String[] p = line.trim().split("\\s+");
            if (p.length == 0) continue;
            switch (p[0]) {
                case "v": pos.add(new float[] { f(p, 1), f(p, 2), f(p, 3) }); break;
                case "vt": uv.add(new float[] { f(p, 1), p.length > 2 ? f(p, 2) : 0 }); break;
                case "usemtl": mat = p.length > 1 ? p[1] : ""; break;
                case "mtllib":
                    if (p.length > 1) readMtl(files, dir, line.trim().substring(7).trim(), matTexture, matColor);
                    break;
                case "f": {
                    int n = p.length - 1;
                    int[] vi = new int[n], ti = new int[n];
                    for (int i = 0; i < n; i++) {
                        String[] q = p[i + 1].split("/");
                        vi[i] = index(q[0], pos.size());
                        ti[i] = q.length > 1 && !q[1].isEmpty() ? index(q[1], uv.size()) : -1;
                    }
                    for (int i = 1; i + 1 < n; i++) { // fan
                        Tri t = new Tri();
                        t.v = new int[] { vi[0], vi[i], vi[i + 1] };
                        t.t = new int[] { ti[0], ti[i], ti[i + 1] };
                        t.mat = mat;
                        tris.add(t);
                    }
                    break;
                }
                default: break;
            }
        }
        if (tris.isEmpty()) throw new IOException("The model has no faces");

        // Normalize: feet at 0, height 1, centered on the torso.
        float minY = Float.MAX_VALUE, maxY = -Float.MAX_VALUE;
        for (float[] v : pos) { minY = Math.min(minY, v[1]); maxY = Math.max(maxY, v[1]); }
        float height = Math.max(maxY - minY, 1e-4f);
        double cx = 0, cz = 0;
        int cn = 0;
        for (float[] v : pos) {
            float h = (v[1] - minY) / height;
            if (h > 0.45f && h < 0.65f) { cx += v[0]; cz += v[2]; cn++; }
        }
        if (cn == 0) for (float[] v : pos) { cx += v[0]; cz += v[2]; cn++; }
        cx /= cn;
        cz /= cn;
        List<float[]> np = new ArrayList<>();
        for (float[] v : pos) {
            np.add(new float[] { (float) ((v[0] - cx) / height), (v[1] - minY) / height, (float) ((v[2] - cz) / height) });
        }

        // Pieces: most game rips are built from separate parts (head, sleeves, hands...). Find
        // them (triangles connected through shared corners) so each part moves as one.
        int[] parent = new int[np.size()];
        for (int i = 0; i < parent.length; i++) parent[i] = i;
        Map<String, Integer> samePos = new HashMap<>();
        for (int i = 0; i < np.size(); i++) {
            float[] v = np.get(i);
            String k = Math.round(v[0] * 10000) + "," + Math.round(v[1] * 10000) + "," + Math.round(v[2] * 10000);
            Integer o = samePos.putIfAbsent(k, i);
            if (o != null) union(parent, i, o);
        }
        for (Tri t : tris) {
            union(parent, t.v[0], t.v[1]);
            union(parent, t.v[0], t.v[2]);
        }
        Map<Integer, List<Tri>> pieces = new HashMap<>();
        for (Tri t : tris) pieces.computeIfAbsent(find(parent, t.v[0]), x -> new ArrayList<>()).add(t);

        // Facing: arms usually reach a little forward. If the arm pieces sit behind the body,
        // the model faces -Z: turn it around.
        float armZ = 0;
        int armCount = 0;
        for (List<Tri> piece : pieces.values()) {
            if (piece.size() >= tris.size() * 0.4f) continue;
            float[] c = center(np, piece);
            if (c[1] >= 0.40f && c[1] < 0.64f && Math.abs(c[0]) > 0.06f) { armZ += c[2]; armCount++; }
        }
        if (armCount > 0 && armZ / armCount < -0.03f) {
            for (float[] v : np) { v[0] = -v[0]; v[2] = -v[2]; }
        }

        float lowerHalf = 0;
        for (float[] v : np) if (v[1] > 0.1f && v[1] < 0.3f) lowerHalf = Math.max(lowerHalf, Math.abs(v[0]));
        boolean dress = lowerHalf > 0.2f; // a skirt or robe wider than legs apart

        // Joint for each triangle: small pieces go whole; a big single mesh is cut per triangle.
        Map<Tri, Integer> triLimb = new HashMap<>();
        for (List<Tri> piece : pieces.values()) {
            if (piece.size() >= tris.size() * 0.4f) {
                for (Tri t : piece) triLimb.put(t, limbFor(center(np, java.util.Collections.singletonList(t)), dress, true));
            } else {
                int limb = limbFor(center(np, piece), dress, false);
                for (Tri t : piece) triLimb.put(t, limb);
            }
        }

        // Textures -> 64x64 tiles.
        List<short[]> tiles = new ArrayList<>();
        Map<String, Integer> textureFirstTile = new HashMap<>(); // texture -> first of its 16 tiles
        Map<String, Integer> solidTile = new HashMap<>();

        // Groups by (limb, tile).
        Map<Long, List<Tri>> groups = new LinkedHashMap<>();
        Map<Tri, float[][]> triUv = new HashMap<>();
        for (Tri t : tris) {
            int limb = triLimb.get(t);

            String tex = matTexture.get(t.mat);
            int tile;
            float[][] st = new float[3][2];
            Bitmap bmp = tex != null ? loadTexture(files, dir, tex) : null;
            if (bmp != null) {
                Integer first = textureFirstTile.get(tex);
                if (first == null) {
                    first = tiles.size();
                    textureFirstTile.put(tex, first);
                    cutTiles(bmp, tiles);
                }
                // Which tile: where the triangle's UV center falls.
                float uc = 0, vc = 0;
                float[][] raw = new float[3][2];
                for (int k = 0; k < 3; k++) {
                    float[] q = t.t[k] >= 0 && t.t[k] < uv.size() ? uv.get(t.t[k]) : new float[] { 0, 0 };
                    raw[k][0] = q[0];
                    raw[k][1] = 1f - q[1]; // OBJ v goes up; images go down
                    uc += raw[k][0] / 3f;
                    vc += raw[k][1] / 3f;
                }
                float wu = (float) Math.floor(uc), wv = (float) Math.floor(vc); // wrapped UVs
                int per = ATLAS / TILE;
                int tx = clamp((int) ((uc - wu) * per), 0, per - 1);
                int ty = clamp((int) ((vc - wv) * per), 0, per - 1);
                tile = first + ty * per + tx;
                for (int k = 0; k < 3; k++) {
                    st[k][0] = (raw[k][0] - wu) * per - tx;
                    st[k][1] = (raw[k][1] - wv) * per - ty;
                }
            } else {
                int[] col = matColor.containsKey(t.mat) ? matColor.get(t.mat) : new int[] { 200, 200, 200 };
                String key = col[0] + "," + col[1] + "," + col[2];
                Integer s = solidTile.get(key);
                if (s == null) {
                    s = tiles.size();
                    solidTile.put(key, s);
                    tiles.add(solid(col));
                }
                tile = s;
                for (int k = 0; k < 3; k++) { st[k][0] = 0.5f; st[k][1] = 0.5f; }
            }
            triUv.put(t, st);
            groups.computeIfAbsent(((long) limb << 32) | tile, x -> new ArrayList<>()).add(t);
        }
        if (tiles.size() > 4000) throw new IOException("Too many textures");

        // Write.
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] nameBytes = name.getBytes(StandardCharsets.UTF_8);
        if (nameBytes.length > 64) nameBytes = java.util.Arrays.copyOf(nameBytes, 64);
        ByteBuffer head = le(4 + 4 + 2);
        head.put("CPSK".getBytes(StandardCharsets.US_ASCII)).putInt(1).putShort((short) nameBytes.length);
        out.write(head.array());
        out.write(nameBytes);
        out.write(le(2).putShort((short) tiles.size()).array());
        for (short[] t : tiles) {
            ByteBuffer b = ByteBuffer.allocate(TILE * TILE * 2).order(ByteOrder.BIG_ENDIAN);
            for (short px : t) b.putShort(px);
            out.write(b.array());
        }
        out.write(le(2).putShort((short) groups.size()).array());
        for (Map.Entry<Long, List<Tri>> g : groups.entrySet()) {
            int limb = (int) (g.getKey() >> 32), tile = (int) (long) (g.getKey() & 0xFFFFFFFFL);
            List<Tri> list = g.getValue();
            // Corners are per triangle (UVs and normals differ per face), flat shaded.
            ByteBuffer b = le(6 + list.size() * 3 * 32 + list.size() * 6);
            b.put((byte) limb).put((byte) tile).putShort((short) (list.size() * 3)).putShort((short) list.size());
            for (Tri t : list) {
                float[] a = np.get(t.v[0]), bb = np.get(t.v[1]), c = np.get(t.v[2]);
                float[] n = normal(a, bb, c);
                float[][] st = triUv.get(t);
                for (int k = 0; k < 3; k++) {
                    float[] v = np.get(t.v[k]);
                    b.putFloat(v[0]).putFloat(v[1]).putFloat(v[2]).putFloat(st[k][0]).putFloat(st[k][1])
                            .putFloat(n[0]).putFloat(n[1]).putFloat(n[2]);
                }
            }
            for (int i = 0; i < list.size(); i++) {
                b.putShort((short) (i * 3)).putShort((short) (i * 3 + 1)).putShort((short) (i * 3 + 2));
            }
            out.write(b.array());
        }

        String id = name.toLowerCase(Locale.ROOT).replaceAll("[^a-z0-9]+", "_").replaceAll("^_|_$", "");
        if (id.isEmpty()) id = "character";
        File dirOut = charactersDir();
        if (!dirOut.exists() && !dirOut.mkdirs()) throw new IOException("Couldn't create " + dirOut);
        File dest = new File(dirOut, id + ".cpsk");
        try (OutputStream o = new FileOutputStream(dest)) {
            out.writeTo(o);
        }
        return id;
    }

    /**
     * Characters that come with the app (assets/coop_characters/*.cpsk), copied to the device so
     * they show up like imported ones. Peach: Mario Party model ripped by Alec Pike.
     */
    static void installBundled(android.content.Context context) {
        try {
            String[] names = context.getAssets().list("coop_characters");
            if (names == null) return;
            File dir = charactersDir();
            if (!dir.exists() && !dir.mkdirs()) return;
            for (String n : names) {
                if (!n.endsWith(".cpsk")) continue;
                byte[] data;
                try (InputStream in = context.getAssets().open("coop_characters/" + n)) {
                    data = readAll(in);
                }
                File dest = new File(dir, n);
                if (dest.exists() && dest.length() == data.length) continue; // already there
                try (OutputStream o = new FileOutputStream(dest)) {
                    o.write(data);
                }
            }
        } catch (IOException ignored) {
        }
    }

    static boolean delete(String id) {
        return new File(charactersDir(), id + ".cpsk").delete();
    }

    /**
     * Which of Link's joints a piece (or a triangle of one big mesh) follows, by its center:
     * x across, y up (0 = feet, 1 = top of the head), z forward.
     */
    private static int limbFor(float[] c, boolean dress, boolean bodyMesh) {
        float h = c[1], x = c[0];
        boolean right = x < 0; // facing +Z, the character's right side is -X
        if (h >= 0.64f) return HEAD;
        if (h >= 0.40f) {
            if (Math.abs(x) > (bodyMesh ? 0.12f : 0.06f)) {
                if (h < 0.535f) return right ? R_FOREARM : L_FOREARM;
                return right ? R_SHOULDER : L_SHOULDER;
            }
            return TORSO;
        }
        if (h < 0.04f) return right ? R_FOOT : L_FOOT;
        if (dress) return WAIST; // a dress or robe moves with the hips
        if (h >= 0.34f && Math.abs(x) < 0.04f) return WAIST;
        if (h >= 0.2f) return right ? R_THIGH : L_THIGH;
        return right ? R_SHIN : L_SHIN;
    }

    private static float[] center(List<float[]> np, List<Tri> tris) {
        float[] c = new float[3];
        int n = 0;
        for (Tri t : tris) {
            for (int k = 0; k < 3; k++) {
                float[] v = np.get(t.v[k]);
                c[0] += v[0]; c[1] += v[1]; c[2] += v[2];
                n++;
            }
        }
        if (n > 0) { c[0] /= n; c[1] /= n; c[2] /= n; }
        return c;
    }

    private static int find(int[] parent, int a) {
        while (parent[a] != a) { parent[a] = parent[parent[a]]; a = parent[a]; }
        return a;
    }

    private static void union(int[] parent, int a, int b) {
        parent[find(parent, a)] = find(parent, b);
    }

    private static float[] normal(float[] a, float[] b, float[] c) {
        float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2];
        float vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
        float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
        float len = (float) Math.sqrt(nx * nx + ny * ny + nz * nz);
        if (len < 1e-9f) return new float[] { 0, 1, 0 };
        return new float[] { nx / len, ny / len, nz / len };
    }

    private static void cutTiles(Bitmap bmp, List<short[]> tiles) {
        Bitmap atlas = Bitmap.createScaledBitmap(bmp, ATLAS, ATLAS, true);
        int per = ATLAS / TILE;
        int[] px = new int[TILE * TILE];
        for (int ty = 0; ty < per; ty++) {
            for (int tx = 0; tx < per; tx++) {
                atlas.getPixels(px, 0, TILE, tx * TILE, ty * TILE, TILE, TILE);
                short[] t = new short[TILE * TILE];
                for (int i = 0; i < px.length; i++) t[i] = rgba5551(px[i]);
                tiles.add(t);
            }
        }
    }

    private static short[] solid(int[] rgb) {
        short[] t = new short[TILE * TILE];
        short c = rgba5551(0xFF000000 | (rgb[0] << 16) | (rgb[1] << 8) | rgb[2]);
        java.util.Arrays.fill(t, c);
        return t;
    }

    private static short rgba5551(int argb) {
        int a = (argb >>> 24) >= 128 ? 1 : 0;
        int r = (argb >> 19) & 0x1F, g = (argb >> 11) & 0x1F, b = (argb >> 3) & 0x1F;
        return (short) ((r << 11) | (g << 6) | (b << 1) | a);
    }

    private static Bitmap loadTexture(Map<String, byte[]> files, String dir, String tex) {
        String want = tex.replace('\\', '/');
        String base = want.contains("/") ? want.substring(want.lastIndexOf('/') + 1) : want;
        byte[] data = files.get(dir + want);
        if (data == null) {
            for (Map.Entry<String, byte[]> e : files.entrySet()) { // anywhere in the zip, by file name
                String k = e.getKey();
                String kb = k.contains("/") ? k.substring(k.lastIndexOf('/') + 1) : k;
                if (kb.equalsIgnoreCase(base)) { data = e.getValue(); break; }
            }
        }
        if (data == null) return null;
        Bitmap b = BitmapFactory.decodeByteArray(data, 0, data.length);
        return b;
    }

    private static void readMtl(Map<String, byte[]> files, String dir, String mtlName, Map<String, String> tex,
                                Map<String, int[]> color) {
        byte[] data = files.get(dir + mtlName);
        if (data == null) {
            for (Map.Entry<String, byte[]> e : files.entrySet()) {
                if (e.getKey().toLowerCase(Locale.ROOT).endsWith(".mtl")) { data = e.getValue(); break; }
            }
        }
        if (data == null) return;
        String cur = null;
        for (String line : new String(data, StandardCharsets.UTF_8).split("\r?\n")) {
            String t = line.trim();
            String[] p = t.split("\\s+");
            if (p.length < 2) continue;
            if (p[0].equals("newmtl")) cur = p[1];
            else if (cur != null && p[0].equals("map_Kd")) tex.put(cur, t.substring(t.lastIndexOf(' ') + 1));
            else if (cur != null && p[0].equals("Kd") && p.length >= 4) {
                color.put(cur, new int[] { c255(p[1]), c255(p[2]), c255(p[3]) });
            }
        }
    }

    private static int c255(String s) {
        try { return clamp((int) (Float.parseFloat(s) * 255), 0, 255); } catch (NumberFormatException e) { return 200; }
    }

    private static int index(String s, int count) {
        int i = Integer.parseInt(s);
        return i < 0 ? count + i : i - 1;
    }

    private static float f(String[] p, int i) {
        try { return i < p.length ? Float.parseFloat(p[i]) : 0; } catch (NumberFormatException e) { return 0; }
    }

    private static int clamp(int v, int lo, int hi) { return Math.max(lo, Math.min(hi, v)); }

    private static ByteBuffer le(int n) { return ByteBuffer.allocate(n).order(ByteOrder.LITTLE_ENDIAN); }

    private static byte[] readAll(InputStream in) throws IOException {
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        byte[] buf = new byte[65536];
        int n;
        while ((n = in.read(buf)) > 0) o.write(buf, 0, n);
        return o.toByteArray();
    }
}
