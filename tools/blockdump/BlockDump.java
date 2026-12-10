/*
 * BlockDump.java - dump the 26.x block registry from the player's own client jar.
 *
 * Output 1 (states):     "stateId|minecraft:block_id" per line
 * Output 2 (blocks):     "minecraft:block_id|destroyTime|requiresCorrectTool"
 *
 * destroyTime is the vanilla hardness used by BlockBehaviour#getDestroyProgress:
 * negative means unbreakable (bedrock, barrier, ...).
 *
 * Usage:
 *   javac -d build tools/blockdump/BlockDump.java
 *   java -cp build BlockDump --jar <client.jar> --libs <libraries> --out <states> --blocks <blocks>
 */
import java.io.*;
import java.lang.reflect.*;
import java.net.*;
import java.nio.file.*;
import java.util.*;
import java.util.stream.*;

public final class BlockDump {
    public static void main(String[] args) throws Exception {
        File jar = null, libs = null, out = null, blocksOut = null;
        for (int i = 0; i < args.length; i++) {
            switch (args[i]) {
                case "--jar": jar = new File(args[++i]); break;
                case "--libs": libs = new File(args[++i]); break;
                case "--out": out = new File(args[++i]); break;
                case "--blocks": blocksOut = new File(args[++i]); break;
                default: System.err.println("unknown argument: " + args[i]); System.exit(2);
            }
        }
        if (jar == null || out == null) {
            System.err.println("BlockDump --jar <client.jar> --libs <libraries> --out <states> [--blocks <blocks>]");
            System.exit(2);
        }
        if (!jar.isFile()) { System.err.println("jar not found: " + jar); System.exit(2); }

        /* Use the exact launcher classpath when --libs is omitted (the caller
         * built it from versions/26.3/26.3.json, so every library version is
         * the one Minecraft itself uses). Otherwise assemble one from --libs. */
        ClassLoader cl;
        if (libs == null) {
            cl = BlockDump.class.getClassLoader();
        } else {
            List<URL> urls = new ArrayList<>();
            urls.add(jar.toURI().toURL());
            if (!libs.isDirectory()) { System.err.println("libraries folder not found: " + libs); System.exit(2); }
            List<Path> jars = new ArrayList<>();
            try (Stream<Path> s = Files.walk(libs.toPath())) {
                s.filter(p -> p.toString().endsWith(".jar")).forEach(jars::add);
            }
            jars.sort((a, b) -> b.toString().compareTo(a.toString()));
            for (Path p : jars) {
                try { urls.add(p.toUri().toURL()); } catch (Exception ignored) {}
            }
            cl = new URLClassLoader(urls.toArray(new URL[0]), ClassLoader.getPlatformClassLoader());
        }
        Thread.currentThread().setContextClassLoader(cl);

        /* Registries are populated by the server bootstrap; without it
         * BuiltInRegistries.BLOCK is empty. Bootstrap needs the jar's version
         * metadata first (otherwise "Game version not set"). */
        Class<?> shared = Class.forName("net.minecraft.SharedConstants", true, cl);
        shared.getMethod("tryDetectVersion").invoke(null);
        Class<?> bootstrap = Class.forName("net.minecraft.server.Bootstrap", true, cl);
        bootstrap.getMethod("bootStrap").invoke(null);

        Class<?> blockCls = Class.forName("net.minecraft.world.level.block.Block", true, cl);
        Class<?> baseCls = Class.forName("net.minecraft.world.level.block.state.BlockBehaviour$BlockStateBase", true, cl);
        Method stateById = blockCls.getMethod("stateById", int.class);
        Method getBlock = baseCls.getMethod("getBlock");
        Field registryField = blockCls.getDeclaredField("BLOCK_STATE_REGISTRY");
        registryField.setAccessible(true);
        Object registry = registryField.get(null);
        int size = (Integer) registry.getClass().getMethod("size").invoke(registry);

        Class<?> regsCls = Class.forName("net.minecraft.core.registries.BuiltInRegistries", true, cl);
        Object blockRegistry = regsCls.getField("BLOCK").get(null);
        Class<?> registryIface = Class.forName("net.minecraft.core.Registry", true, cl);
        Method getKey = registryIface.getMethod("getKey", Object.class);

        PrintWriter w = new PrintWriter(new OutputStreamWriter(new FileOutputStream(out), "UTF-8"));
        LinkedHashMap<String, Object> uniqueBlocks = new LinkedHashMap<>();
        int written = 0;
        for (int id = 0; id < size; id++) {
            Object state = stateById.invoke(null, id);
            if (state == null) continue;
            Object block = getBlock.invoke(state);
            Object key = getKey.invoke(blockRegistry, block);
            String name = key != null ? key.toString() : "minecraft:air";
            w.println(id + "|" + name);
            uniqueBlocks.putIfAbsent(name, block);
            written++;
        }
        w.close();
        System.out.println("block states: " + written + " / " + size + " -> " + out.getAbsolutePath());

        if (blocksOut != null) {
            Class<?> behaviour = Class.forName("net.minecraft.world.level.block.state.BlockBehaviour", true, cl);
            Field destroyTime = null;
            Field requiresTool = null;
            Field propsField = null;
            try { propsField = behaviour.getDeclaredField("properties"); propsField.setAccessible(true); } catch (Exception ignored) {}
            Class<?> propsCls = Class.forName("net.minecraft.world.level.block.state.BlockBehaviour$Properties", true, cl);
            for (Field f : propsCls.getDeclaredFields()) {
                String n = f.getName().toLowerCase(Locale.ROOT);
                if (destroyTime == null && (n.contains("destroy") || n.contains("hardness"))) {
                    destroyTime = f;
                }
                if (requiresTool == null && n.contains("tool")) {
                    requiresTool = f;
                }
            }
            if (destroyTime == null) {
                StringBuilder sb = new StringBuilder();
                for (Field f : propsCls.getDeclaredFields()) sb.append(f.getName()).append(' ');
                System.err.println("Properties fields: " + sb);
            }
            if (destroyTime != null) destroyTime.setAccessible(true);
            if (requiresTool != null) requiresTool.setAccessible(true);
            PrintWriter b = new PrintWriter(new OutputStreamWriter(new FileOutputStream(blocksOut), "UTF-8"));
            for (Map.Entry<String, Object> e : uniqueBlocks.entrySet()) {
                float hardness = -1.0f;
                boolean req = false;
                Object props = null;
                try {
                    if (propsField != null) props = propsField.get(e.getValue());
                } catch (Exception ignored) {}
                try {
                    if (destroyTime != null && props != null) hardness = destroyTime.getFloat(props);
                } catch (Exception ignored) {}
                try {
                    if (requiresTool != null && props != null) req = requiresTool.getBoolean(props);
                } catch (Exception ignored) {}
                b.println(e.getKey() + "|" + hardness + "|" + (req ? "1" : "0"));
            }
            b.close();
            System.out.println("blocks: " + uniqueBlocks.size() + " -> " + blocksOut.getAbsolutePath());
        }
    }
}
