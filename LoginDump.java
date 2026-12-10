import java.awt.BorderLayout;
import java.awt.Dimension;
import java.awt.FlowLayout;
import java.awt.Font;
import java.awt.GraphicsEnvironment;
import java.awt.Rectangle;
import java.awt.Toolkit;
import java.awt.datatransfer.StringSelection;
import java.io.File;
import java.io.FileOutputStream;
import java.io.OutputStreamWriter;
import java.io.Writer;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import javax.swing.BorderFactory;
import javax.swing.JButton;
import javax.swing.JCheckBox;
import javax.swing.JFileChooser;
import javax.swing.JFrame;
import javax.swing.JLabel;
import javax.swing.JOptionPane;
import javax.swing.JPanel;
import javax.swing.JScrollPane;
import javax.swing.JTextArea;
import javax.swing.SwingUtilities;

/**
 * LoginDump —— 最小的“假游戏主类”，并把启动器发给游戏的登录消息显示出来。
 *
 * <p>启动器（PCL-CE 等）不通过文件传账号，而是把账号信息拼进 Java 命令行：
 * {@code --username/--uuid/--accessToken/--userType/--xuid/--clientId ...}。
 * 把本类换成版本的 mainClass 启动，就能看到这些参数。
 *
 * <p>两种运行形态：
 * <ul>
 *   <li>带参数启动（启动器 / {@code java -jar ...}）：只往 stdout 打印，不弹窗，供游戏日志收集；</li>
 *   <li>双击、无参数、或加 {@code --gui}：弹一个窗口显示同样的内容，可复制 / 另存。</li>
 * </ul>
 *
 * <p>可选参数：{@code --full}（原样打印 accessToken）、{@code --json}（附一行 JSON）、{@code --gui}。
 * 也可用系统属性开启原始令牌：{@code -Dlogindump.full=true}
 *
 * <p>控制台输出刻意只用 ASCII：Windows 上 Java 8 按 GBK 输出、Java 9+ 被启动器强制 UTF-8，
 * 中文标签在部分组合下会在日志里乱码；窗口里是 Swing，中文没问题。语法兼容 Java 8。
 */
public final class LoginDump {

    /** 与登录/账号相关的键（按输出顺序）。 */
    private static final String[] AUTH_KEYS = {
            "username", "uuid", "accessToken", "userType", "xuid", "clientId", "profileProperties"
    };

    /** 解析后的参数：键 -> 该键出现的所有值（同一键可能重复出现）。 */
    private static final Map<String, List<String>> KV = new LinkedHashMap<String, List<String>>();

    public static void main(String[] args) {
        boolean full = false;
        boolean json = false;
        boolean gui = false;
        List<String> kept = new ArrayList<String>();
        for (String arg : args) {
            if ("--full".equalsIgnoreCase(arg)) {
                full = true;
            } else if ("--json".equalsIgnoreCase(arg)) {
                json = true;
            } else if ("--gui".equalsIgnoreCase(arg)) {
                gui = true;
            } else {
                kept.add(arg);
            }
        }
        full = full
                || "true".equalsIgnoreCase(System.getProperty("logindump.full"))
                || "1".equals(System.getProperty("logindump.full"))
                || "1".equals(System.getenv("LOGIN_DUMP_FULL"));

        parse(kept);

        // 双击运行时没有参数：直接弹窗，否则窗口一闪而过、看上去“什么都没发生”。
        if ((gui || kept.isEmpty()) && showWindow(kept, full, json)) {
            return;
        }
        System.out.print(buildReport(kept, full, json));
        System.out.flush();
    }

    // ------------------------------------------------------------------ 解析

    /** 把 {@code --key value [value...]} 解析成 map；以 '-' 开头且长度 > 1 的视为新键。 */
    private static void parse(List<String> args) {
        for (int i = 0; i < args.size(); i++) {
            String cur = args.get(i);
            if (!isFlag(cur)) {
                continue;
            }
            String key = cur.replaceFirst("^-+", "");
            List<String> values = new ArrayList<String>();
            int j = i + 1;
            while (j < args.size() && !isFlag(args.get(j))) {
                values.add(args.get(j));
                j++;
            }
            List<String> bucket = KV.get(key);
            if (bucket == null) {
                bucket = new ArrayList<String>();
                KV.put(key, bucket);
            }
            bucket.addAll(values);
            i = j - 1;
        }
    }

    private static boolean isFlag(String token) {
        return token != null && token.length() > 1 && token.charAt(0) == '-';
    }

    // ------------------------------------------------------------------ 报告

    /** 生成完整报告。控制台与窗口共用同一份文本，便于对照。 */
    private static String buildReport(List<String> args, boolean full, boolean json) {
        StringBuilder sb = new StringBuilder();
        appendHeader(sb, args.size());
        appendRawArgs(sb, args);
        appendAuthSection(sb, full);
        appendVerdict(sb, full);
        if (json) {
            sb.append(System.lineSeparator()).append("----- JSON -----").append(System.lineSeparator());
            sb.append(toJson(full)).append(System.lineSeparator());
        }
        sb.append(System.lineSeparator());
        sb.append("===== LoginDump done =====").append(System.lineSeparator());
        return sb.toString();
    }

    private static void appendHeader(StringBuilder sb, int argCount) {
        sb.append("===== LoginDump : login messages received from the launcher =====").append(NL);
        sb.append("Java       : ").append(System.getProperty("java.version"))
                .append(" (").append(System.getProperty("java.vendor")).append(")").append(NL);
        sb.append("OS         : ").append(System.getProperty("os.name"))
                .append(" ").append(System.getProperty("os.arch")).append(NL);
        sb.append("Working dir: ").append(System.getProperty("user.dir")).append(NL);
        sb.append("Arg count  : ").append(argCount).append(NL);
    }

    /** 原样打印全部参数，一行一个，带序号，方便与启动器日志对照。 */
    private static void appendRawArgs(StringBuilder sb, List<String> args) {
        sb.append(NL).append("----- all arguments (raw order) -----").append(NL);
        for (int i = 0; i < args.size(); i++) {
            sb.append('[').append(i).append("] ").append(args.get(i)).append(NL);
        }
    }

    /** 只挑出账号相关项，输出可读表格。 */
    private static void appendAuthSection(StringBuilder sb, boolean full) {
        sb.append(NL).append("----- login messages (account related) -----").append(NL);
        List<String> missing = new ArrayList<String>();
        for (String key : AUTH_KEYS) {
            List<String> values = KV.get(key);
            if (values == null || values.isEmpty()) {
                missing.add(key);
                continue;
            }
            for (String value : values) {
                String shown = "accessToken".equals(key) ? mask(value, full) : value;
                sb.append(pad(key)).append(" = ").append(shown).append(NL);
            }
        }
        if (!missing.isEmpty()) {
            sb.append(pad("(not present)")).append(" = ").append(join(missing, ", ")).append(NL);
        }
        List<String> token = KV.get("accessToken");
        if (token != null && !token.isEmpty() && !full) {
            sb.append(NL)
                    .append("accessToken masked (length ").append(token.get(0).length())
                    .append("); rerun with --full or -Dlogindump.full=true to print the raw value")
                    .append(NL);
        }
    }

    /** 粗略判定这次是哪种登录方式，用来确认启动器确实走了正版链路。 */
    private static void appendVerdict(StringBuilder sb, boolean full) {
        String userType = first("userType");
        String token = first("accessToken");
        String uuid = first("uuid");

        sb.append(NL).append("----- login kind -----").append(NL);
        if (userType == null) {
            sb.append("no --userType received (typical for offline instances)").append(NL);
        } else if ("msa".equalsIgnoreCase(userType)) {
            sb.append("userType = msa -> Microsoft account (Minecraft token issued via Xbox Live + XSTS)").append(NL);
        } else if ("mojang".equalsIgnoreCase(userType)) {
            sb.append("userType = mojang -> legacy Mojang account").append(NL);
        } else if ("legacy".equalsIgnoreCase(userType)) {
            sb.append("userType = legacy -> offline / third-party login").append(NL);
        } else {
            sb.append("userType = ").append(userType).append(NL);
        }
        if (token != null && uuid != null && token.equalsIgnoreCase(uuid)) {
            sb.append("accessToken == uuid -> offline login (PCL substitutes the UUID for the token)").append(NL);
        }
        if (uuid != null) {
            sb.append("uuid is 32 chars without dashes: ").append(uuid.length() == 32).append(NL);
        }
        sb.append(NL).append("----- one-line summary (easy to copy) -----").append(NL);
        sb.append("LOGIN username=").append(nullToEmpty(first("username")))
                .append(" uuid=").append(nullToEmpty(uuid))
                .append(" userType=").append(nullToEmpty(userType))
                .append(" accessToken=").append(mask(nullToEmpty(token), full)).append(NL);
    }

    private static String toJson(boolean full) {
        StringBuilder sb = new StringBuilder();
        sb.append('{');
        for (int i = 0; i < AUTH_KEYS.length; i++) {
            String key = AUTH_KEYS[i];
            String value = nullToEmpty(first(key));
            if ("accessToken".equals(key)) {
                value = mask(value, full);
            }
            if (i > 0) {
                sb.append(',');
            }
            sb.append('"').append(key).append("\":\"").append(escape(value)).append('"');
        }
        sb.append('}');
        return sb.toString();
    }

    // ------------------------------------------------------------------ 窗口

    /**
     * 打开窗口。
     *
     * @return true 表示窗口已打开；headless 或被环境拒绝时返回 false，由调用方退回控制台输出
     */
    private static boolean showWindow(final List<String> args, final boolean full, final boolean json) {
        if (GraphicsEnvironment.isHeadless()) {
            return false;
        }
        try {
            SwingUtilities.invokeAndWait(new Runnable() {
                @Override
                public void run() {
                    new DumpFrame(args, full, json).setVisible(true);
                }
            });
            return true;
        } catch (Throwable ex) {
            return false;
        }
    }

    private static final String NL = System.lineSeparator();

    private static final class DumpFrame extends JFrame {
        private static final long serialVersionUID = 1L;

        private final List<String> args;
        private final boolean json;
        private final JTextArea area = new JTextArea();
        private final JCheckBox fullBox = new JCheckBox("显示完整 accessToken（等同 --full）");
        private final JLabel status = new JLabel("");

        DumpFrame(List<String> args, boolean full, boolean json) {
            super("LoginDump - 启动器登录消息");
            this.args = args;
            this.json = json;

            setDefaultCloseOperation(JFrame.EXIT_ON_CLOSE);

            area.setEditable(false);
            area.setLineWrap(false);
            area.setFont(new Font(Font.MONOSPACED, Font.PLAIN, 13));
            area.setText(buildReport(args, full, json));
            area.setCaretPosition(0);

            // 用可换行的 JTextArea 当提示条：JLabel 的 HTML 不会按窗口宽度自动折行
            JTextArea hint = new JTextArea(
                    "本次收到 " + args.size() + " 个启动参数。双击运行时没有参数是正常的 —— 要抓真实登录消息，"
                            + "请把本 jar 填进实例的「Classpath 头部附加」，再把 versions\\<版本>\\<版本>.json 里的 "
                            + "mainClass 改成 LoginDump，然后用微软账号启动；那种情况下本程序只往控制台 / 游戏日志打印，不弹窗。"
                            + "勾选下方复选框可查看未打码的 accessToken。");
            hint.setEditable(false);
            hint.setLineWrap(true);
            hint.setWrapStyleWord(true);
            hint.setOpaque(false);
            hint.setFocusable(false);
            hint.setRows(3);
            hint.setBorder(BorderFactory.createEmptyBorder(8, 10, 4, 10));

            fullBox.setSelected(full);
            fullBox.addActionListener(e -> {
                area.setText(buildReport(this.args, fullBox.isSelected(), this.json));
                area.setCaretPosition(0);
            });

            JButton copy = new JButton("复制全部");
            copy.addActionListener(e -> {
                Toolkit.getDefaultToolkit().getSystemClipboard()
                        .setContents(new StringSelection(area.getText()), null);
                status.setText("已复制到剪贴板");
            });

            JButton save = new JButton("另存为文本…");
            save.addActionListener(e -> saveToFile());

            JButton close = new JButton("关闭");
            close.addActionListener(e -> dispose());

            JPanel bottom = new JPanel(new FlowLayout(FlowLayout.LEFT, 6, 6));
            bottom.add(copy);
            bottom.add(save);
            bottom.add(fullBox);
            bottom.add(close);
            bottom.add(status);

            JPanel root = new JPanel(new BorderLayout());
            root.add(hint, BorderLayout.NORTH);
            root.add(new JScrollPane(area), BorderLayout.CENTER);
            root.add(bottom, BorderLayout.SOUTH);

            setContentPane(root);
            // 不用 pack()：JTextArea 的 preferred width 由内容决定，会把窗口撑得比屏幕还宽。
            // 再按“可用桌面区域”夹一下，避免高 DPI 缩放下窗口超出屏幕。
            Rectangle usable = GraphicsEnvironment.getLocalGraphicsEnvironment().getMaximumWindowBounds();
            setSize(Math.min(820, usable.width - 80), Math.min(560, usable.height - 80));
            setMinimumSize(new Dimension(560, 360));
            setLocationRelativeTo(null);
        }

        private void saveToFile() {
            JFileChooser chooser = new JFileChooser();
            chooser.setDialogTitle("保存登录消息");
            chooser.setSelectedFile(new File("LoginDump.txt"));
            if (chooser.showSaveDialog(this) != JFileChooser.APPROVE_OPTION) {
                return;
            }
            File target = chooser.getSelectedFile();
            Writer writer = null;
            try {
                writer = new OutputStreamWriter(new FileOutputStream(target), "UTF-8");
                writer.write(area.getText());
                status.setText("已保存：" + target.getAbsolutePath());
            } catch (Exception ex) {
                JOptionPane.showMessageDialog(this, "保存失败：" + ex.getMessage(),
                        "LoginDump", JOptionPane.ERROR_MESSAGE);
            } finally {
                closeQuietly(writer);
            }
        }

        private static void closeQuietly(Writer writer) {
            if (writer == null) {
                return;
            }
            try {
                writer.close();
            } catch (Exception ignored) {
                // 忽略
            }
        }
    }

    // ------------------------------------------------------------------ 工具

    private static String first(String key) {
        List<String> values = KV.get(key);
        return values == null || values.isEmpty() ? null : values.get(0);
    }

    private static String mask(String value, boolean full) {
        if (value == null) {
            return "";
        }
        if (full || value.length() <= 10) {
            return value;
        }
        return value.substring(0, 5)
                + "*****"
                + value.substring(value.length() - 5);
    }

    private static String pad(String key) {
        StringBuilder sb = new StringBuilder(key);
        while (sb.length() < 18) {
            sb.append(' ');
        }
        return sb.toString();
    }

    private static String join(List<String> values, String sep) {
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < values.size(); i++) {
            if (i > 0) {
                sb.append(sep);
            }
            sb.append(values.get(i));
        }
        return sb.toString();
    }

    private static String nullToEmpty(String value) {
        return value == null ? "" : value;
    }

    private static String escape(String value) {
        return value.replace("\\", "\\\\").replace("\"", "\\\"");
    }
}
