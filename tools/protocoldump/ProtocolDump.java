/*
 * ProtocolDump.java - print the real Play-state packet ids from the player's
 * own Minecraft 26.x client jar.
 *
 * The C client has to hardcode packet ids that shift between versions. Instead
 * of guessing, this tool asks Minecraft's own protocol tables:
 *
 *   javac -d build/protocoldump tools/protocoldump/ProtocolDump.java
 *   java -cp build/protocoldump ProtocolDump --jar <client.jar> --libs <libraries>
 *
 * Output: <flow> <id> <packet type>, one line per Play packet. Only strings
 * that look like the ones the C client needs are printed by default; pass
 * --all to dump every packet.
 */
import java.io.*;
import java.lang.reflect.*;
import java.net.*;
import java.nio.file.*;
import java.util.*;
import java.util.stream.*;

public final class ProtocolDump {
    public static void main(String[] args) throws Exception {
        File jar = null;
        File libs = null;
        File versionJson = null;
        boolean all = false;
        for (int i = 0; i < args.length; i++) {
            switch (args[i]) {
                case "--jar": jar = new File(args[++i]); break;
                case "--libs": libs = new File(args[++i]); break;
                case "--version": versionJson = new File(args[++i]); break;
                case "--all": all = true; break;
                case "--help": usage(); return;
                default: System.err.println("unknown argument: " + args[i]); usage(); System.exit(2);
            }
        }
        if (jar == null || !jar.isFile()) {
            System.err.println("need --jar <client.jar>");
            System.exit(2);
        }

        List<URL> urls = new ArrayList<>();
        urls.add(jar.toURI().toURL());
        if (versionJson != null && versionJson.isFile() && libs != null) {
            /* Exact classpath from the launcher profile: every library at the
             * version this client actually runs. Picking jars from the whole
             * libraries tree by name loads stale fastutil/authlib versions and
             * Minecraft's bootstrap dies before any id is printed. */
            String text = new String(Files.readAllBytes(versionJson.toPath()), java.nio.charset.StandardCharsets.UTF_8);
            LinkedHashSet<String> seen = new LinkedHashSet<>();
            for (String piece : text.split("\"path\"")) {
                int colon = piece.indexOf(':');
                int q1 = colon < 0 ? -1 : piece.indexOf('"', colon);
                int q2 = q1 < 0 ? -1 : piece.indexOf('"', q1 + 1);
                if (q1 > 0 && q2 > q1) {
                    String rel = piece.substring(q1 + 1, q2);
                    if (rel.endsWith(".jar")) {
                        seen.add(rel);
                    }
                }
            }
            for (String rel : seen) {
                File f = new File(libs, rel.replace('/', File.separatorChar));
                if (f.isFile()) {
                    urls.add(f.toURI().toURL());
                }
            }
        } else if (libs != null && libs.isDirectory()) {
            try (Stream<Path> s = Files.walk(libs.toPath())) {
                s.filter(p -> p.toString().endsWith(".jar"))
                        .sorted(Comparator.reverseOrder()).forEach(p -> {
                    try { urls.add(p.toUri().toURL()); } catch (Exception ignored) {}
                });
            }
        }
        URLClassLoader cl = new URLClassLoader(urls.toArray(new URL[0]),
                                               ClassLoader.getPlatformClassLoader());

        Class<?> shared = Class.forName("net.minecraft.SharedConstants", true, cl);
        shared.getMethod("tryDetectVersion").invoke(null);
        Class<?> boot = Class.forName("net.minecraft.server.Bootstrap", true, cl);
        boot.getMethod("bootStrap").invoke(null);
        Class<?> gp = Class.forName("net.minecraft.network.protocol.game.GameProtocols", true, cl);
        Object cbTemplate = gp.getField("CLIENTBOUND_TEMPLATE").get(null);
        Object sbTemplate = gp.getField("SERVERBOUND_TEMPLATE").get(null);
        dump(cl, "clientbound", cbTemplate, all);
        dump(cl, "serverbound", sbTemplate, all);
    }

    private static void dump(ClassLoader cl, String side, Object template, boolean all)
            throws Exception {
        Method details = template.getClass().getMethod("details");
        details.setAccessible(true);
        Object detail = details.invoke(template);
        Method list = detail.getClass().getMethod("listPackets",
                Class.forName("net.minecraft.network.ProtocolInfo$Details$PacketVisitor", true, cl));
        list.setAccessible(true);
        List<String> rows = new ArrayList<>();
        Object visitor = java.lang.reflect.Proxy.newProxyInstance(cl,
                new Class<?>[] { Class.forName("net.minecraft.network.ProtocolInfo$Details$PacketVisitor", true, cl) },
                (proxy, method, args) -> {
                    if (method.getName().equals("accept")) {
                        Object type = args[0];
                        int id = (Integer) args[1];
                        String name = type.toString();
                        String typeName = type.getClass().getName();
                        rows.add(String.format(Locale.ROOT, "%s 0x%02X %s %s", side, id, name, typeName));
                    }
                    return null;
                });
        list.invoke(detail, visitor);
        Collections.sort(rows);
        String[] wanted = {
            "keep_alive", "player_loaded", "chunk_batch", "position_look",
            "teleport_confirm", "tick_end", "client_command", "window_click",
            "chat_message", "chat_command", "settings", "kick_disconnect",
            "map_chunk", "level_chunk", "disconnect"
        };
        for (String row : rows) {
            String lower = row.toLowerCase(Locale.ROOT);
            boolean hit = false;
            for (String w : wanted) {
                if (lower.contains(w)) {
                    hit = true;
                    break;
                }
            }
            if (all || hit) {
                System.out.println(row);
            }
        }
    }

    private static void usage() {
        System.out.println("ProtocolDump --jar <client.jar> [--libs <libraries>] [--version <profile.json>] [--all]");
    }
}
