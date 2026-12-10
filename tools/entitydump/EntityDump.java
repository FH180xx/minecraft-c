/*
 * EntityDump.java - turn the player's own Minecraft client jar into Minecraft C
 * entity model files (.mcm).
 *
 * It is a reverse-engineering helper, not part of the C runtime. Minecraft's
 * entity models are Java classes; the jar's EntityModelSet.vanilla() bakes
 * every body layer into a ModelPart tree. This program reflects that tree and
 * writes the geometry into a small, documented binary format (see
 * docs/ENTITY_MODEL_FORMAT.md) which the C renderer reads.
 *
 * Usage:
 *   javac -d build tools/entitydump/EntityDump.java
 *   java -cp build EntityDump --jar <client.jar> --libs <libraries dir> --out <dir>
 *
 * --libs may be the .minecraft/libraries folder (jars are found recursively).
 * Only model classes that Minecraft itself can bake are used, so a wrong or
 * modded jar fails loudly instead of producing garbage.
 */
import java.io.*;
import java.lang.reflect.*;
import java.net.*;
import java.nio.file.*;
import java.util.*;
import java.util.stream.*;

public final class EntityDump {
    private static final int MCM_VERSION = 1;

    public static void main(String[] args) throws Exception {
        File jar = null, libs = null, out = null;
        for (int i = 0; i < args.length; i++) {
            switch (args[i]) {
                case "--jar": jar = new File(args[++i]); break;
                case "--libs": libs = new File(args[++i]); break;
                case "--out": out = new File(args[++i]); break;
                case "--help": usage(); return;
                default: System.err.println("unknown argument: " + args[i]); usage(); System.exit(2);
            }
        }
        if (jar == null || out == null) { usage(); System.exit(2); }
        if (!jar.isFile()) { System.err.println("jar not found: " + jar); System.exit(2); }
        out.mkdirs();
        // A stale .mcm from an older Minecraft version would keep a layer name
        // that no longer exists; the folder is a cache, so clear it first.
        File[] oldModels = out.listFiles((dir, name) -> name.endsWith(".mcm"));
        if (oldModels != null) {
            for (File oldModel : oldModels) oldModel.delete();
        }

        List<URL> urls = new ArrayList<>();
        urls.add(jar.toURI().toURL());
        if (libs != null) {
            if (!libs.isDirectory()) { System.err.println("libraries folder not found: " + libs); System.exit(2); }
            try (Stream<Path> s = Files.walk(libs.toPath())) {
                s.filter(p -> p.toString().endsWith(".jar")).sorted().forEach(p -> {
                    try { urls.add(p.toUri().toURL()); } catch (Exception ignored) {}
                });
            }
        }
        URLClassLoader cl = new URLClassLoader(urls.toArray(new URL[0]), ClassLoader.getPlatformClassLoader());
        Class<?> ems = Class.forName("net.minecraft.client.model.geom.EntityModelSet", true, cl);
        Object set = ems.getMethod("vanilla").invoke(null);
        Field rootsField = ems.getDeclaredField("roots");
        rootsField.setAccessible(true);
        @SuppressWarnings("unchecked")
        Map<Object, Object> roots = (Map<Object, Object>) rootsField.get(set);
        System.out.println("baked layers: " + roots.size());

        List<Map.Entry<Object, Object>> list = new ArrayList<>(roots.entrySet());
        list.sort(Comparator.comparing(e -> e.getKey().toString()));

        int ok = 0, fail = 0;
        List<String> index = new ArrayList<>();
        index.add("# layer|file|texw|texh|parts|quads");
        for (Map.Entry<Object, Object> e : list) {
            String layer = e.getKey().toString();
            String file = fileName(layer);
            try {
                int[] tex = new int[2];
                Object root = bake(e.getValue(), tex);
                Stats st = new Stats();
                writeMcm(new File(out, file), layer, tex[0], tex[1], root, st);
                index.add(layer + "|" + file + "|" + tex[0] + "|" + tex[1] + "|" + st.parts + "|" + st.quads);
                ok++;
                System.out.printf("  %-42s %4d parts %6d quads %s%n", layer, st.parts, st.quads, file);
            } catch (Throwable t) {
                fail++;
                Throwable c = t;
                while (c.getCause() != null) c = c.getCause();
                System.err.println("  FAIL " + layer + " :: " + c.getClass().getSimpleName() + ": " + c.getMessage());
            }
        }
        Files.write(out.toPath().resolve("index.txt"), index);
        System.out.println("wrote " + ok + " models, " + fail + " failed -> " + out.getAbsolutePath());
        if (ok == 0) System.exit(1);
    }

    private static void usage() {
        System.out.println("EntityDump --jar <client.jar> --libs <libraries> --out <dir>");
    }

    private static String fileName(String layer) {
        StringBuilder sb = new StringBuilder();
        for (char c : layer.toCharArray()) {
            sb.append(Character.isLetterOrDigit(c) || c == '.' || c == '-' ? c : '_');
        }
        return sb + ".mcm";
    }

    private static Object bake(Object layerDefinition, int[] tex) throws Exception {
        Class<?> c = layerDefinition.getClass();
        Field material = c.getDeclaredField("material");
        material.setAccessible(true);
        Object mat = material.get(layerDefinition);
        Field mw = mat.getClass().getDeclaredField("xTexSize");
        Field mh = mat.getClass().getDeclaredField("yTexSize");
        mw.setAccessible(true);
        mh.setAccessible(true);
        tex[0] = mw.getInt(mat);
        tex[1] = mh.getInt(mat);
        return c.getMethod("bakeRoot").invoke(layerDefinition);
    }

    /* ------------------------------------------------------------- tree ---- */

    private static final class Part {
        String name;
        int parent;
        float x, y, z, rx, ry, rz, sx, sy, sz;
        boolean visible, skipDraw;
        int quadStart;
        int quadCount;
        final List<float[]> quads = new ArrayList<>(); /* 4 * (x,y,z,u,v) + nx,ny,nz */
    }

    private static final class Stats { int parts, quads; }

    private static void collect(Object root, List<Part> parts, Stats st) throws Exception {
        walk(root, "root", -1, parts, st);
    }

    private static void walk(Object mp, String name, int parent, List<Part> parts, Stats st) throws Exception {
        Part p = new Part();
        p.name = name;
        p.parent = parent;
        p.x = f(mp, "x"); p.y = f(mp, "y"); p.z = f(mp, "z");
        p.rx = f(mp, "xRot"); p.ry = f(mp, "yRot"); p.rz = f(mp, "zRot");
        p.sx = f(mp, "xScale"); p.sy = f(mp, "yScale"); p.sz = f(mp, "zScale");
        p.visible = (Boolean) get(mp, "visible");
        p.skipDraw = (Boolean) get(mp, "skipDraw");
        int myIndex = parts.size();
        parts.add(p);

        List<?> cubes = (List<?>) get(mp, "cubes");
        for (Object cube : cubes) {
            Object polys = get(cube, "polygons");
            int n = Array.getLength(polys);
            for (int i = 0; i < n; i++) {
                Object poly = Array.get(polys, i);
                Object[] verts = (Object[]) poly.getClass().getMethod("vertices").invoke(poly);
                if (verts.length != 4) continue;
                float[] q = new float[4 * 5 + 3];
                for (int v = 0; v < 4; v++) {
                    Object vv = verts[v];
                    q[v * 5 + 0] = (Float) vv.getClass().getMethod("x").invoke(vv);
                    q[v * 5 + 1] = (Float) vv.getClass().getMethod("y").invoke(vv);
                    q[v * 5 + 2] = (Float) vv.getClass().getMethod("z").invoke(vv);
                    q[v * 5 + 3] = (Float) vv.getClass().getMethod("u").invoke(vv);
                    q[v * 5 + 4] = (Float) vv.getClass().getMethod("v").invoke(vv);
                }
                float ax = q[5] - q[0], ay = q[6] - q[1], az = q[7] - q[2];
                float bx = q[10] - q[0], by = q[11] - q[1], bz = q[12] - q[2];
                float nx = ay * bz - az * by;
                float ny = az * bx - ax * bz;
                float nz = ax * by - ay * bx;
                float len = (float) Math.sqrt(nx * nx + ny * ny + nz * nz);
                if (len > 1e-6f) { nx /= len; ny /= len; nz /= len; }
                q[20] = nx; q[21] = ny; q[22] = nz;
                p.quads.add(q);
            }
        }
        p.quadStart = st.quads;
        p.quadCount = p.quads.size();
        st.quads += p.quadCount;

        @SuppressWarnings("unchecked")
        Map<String, Object> children = (Map<String, Object>) get(mp, "children");
        List<String> names = new ArrayList<>(children.keySet());
        Collections.sort(names);
        for (String child : names) walk(children.get(child), child, myIndex, parts, st);
        st.parts = Math.max(st.parts, parts.size());
    }

    private static Object get(Object o, String field) throws Exception {
        Field f = o.getClass().getDeclaredField(field);
        f.setAccessible(true);
        return f.get(o);
    }

    private static float f(Object o, String field) throws Exception {
        return ((Number) get(o, field)).floatValue();
    }

    /* ----------------------------------------------------------- output ---- */

    private static void writeMcm(File file, String layer, int tw, int th, Object root, Stats st)
            throws Exception {
        List<Part> parts = new ArrayList<>();
        collect(root, parts, st);

        byte[] name = layer.getBytes("UTF-8");
        File tmp = new File(file.getPath() + ".tmp");
        try (DataOutputStream os = new DataOutputStream(new BufferedOutputStream(new FileOutputStream(tmp)))) {
            os.writeBytes("MCM1");
            le32(os, MCM_VERSION);
            le32(os, tw);
            le32(os, th);
            le32(os, parts.size());
            le32(os, st.quads);
            le32(os, name.length);
            os.write(name);
            for (int i = 0; i < parts.size(); i++) {
                Part p = parts.get(i);
                byte[] pn = p.name.getBytes("UTF-8");
                le16(os, pn.length);
                os.write(pn);
                le16(os, p.parent);
                le32(os, p.quadStart);
                le32(os, p.quadCount);
                le32(os, p.visible ? 1 : 0);
                le32(os, p.skipDraw ? 1 : 0);
                lef(os, p.x); lef(os, p.y); lef(os, p.z);
                lef(os, p.rx); lef(os, p.ry); lef(os, p.rz);
                lef(os, p.sx); lef(os, p.sy); lef(os, p.sz);
            }
            for (Part p : parts) {
                for (float[] q : p.quads) {
                    for (int i = 0; i < 4; i++) {
                        lef(os, q[i * 5 + 0]); lef(os, q[i * 5 + 1]); lef(os, q[i * 5 + 2]);
                        lef(os, q[i * 5 + 3]); lef(os, q[i * 5 + 4]);
                    }
                    lef(os, q[20]); lef(os, q[21]); lef(os, q[22]);
                }
            }
        }
        if (file.exists()) file.delete();
        if (!tmp.renameTo(file)) throw new IOException("cannot rename " + tmp + " to " + file);
    }

    private static void le16(DataOutputStream os, int v) throws IOException {
        os.write(v & 0xff);
        os.write((v >>> 8) & 0xff);
    }

    private static void le32(DataOutputStream os, int v) throws IOException {
        os.write(v & 0xff);
        os.write((v >>> 8) & 0xff);
        os.write((v >>> 16) & 0xff);
        os.write((v >>> 24) & 0xff);
    }

    private static void lef(DataOutputStream os, float v) throws IOException {
        le32(os, Float.floatToIntBits(v));
    }
}
