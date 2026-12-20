package com.codemacro;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.Charset;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.ThreadFactory;
import java.util.concurrent.TimeUnit;

final class ScriptStore {
    static final class Entry {
        final String name;
        final String code;
        final long modified;

        Entry(String name, String code, long modified) {
            this.name = name;
            this.code = code;
            this.modified = modified;
        }
    }

    static final class Draft {
        final String name;
        final String openName;
        final String code;

        Draft(String name, String openName, String code) {
            this.name = name;
            this.openName = openName;
            this.code = code;
        }
    }

    private static final Charset UTF8 = Charset.forName("UTF-8");
    static final int MAX_ENCODED = 240;
    private static final String EXT = ".lua";
    private static final char[] HEX = "0123456789ABCDEF".toCharArray();

    private final File dir;
    private final File draftFile;
    private final ExecutorService io = Executors.newSingleThreadExecutor(new ThreadFactory() {
        @Override
        public Thread newThread(Runnable r) {
            Thread t = new Thread(r, "CodeMacro-store");
            t.setDaemon(true);
            return t;
        }
    });

    ScriptStore(File dataDir) {
        dir = new File(dataDir, "scripts");
        draftFile = new File(dataDir, "draft.txt");
        dir.mkdirs();
    }

    static String encode(String name) {
        byte[] b = name.getBytes(UTF8);
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < b.length; i++) {
            int c = b[i] & 0xFF;
            boolean plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
                    || c == '_' || c == '-' || c == ' ' || (c == '.' && i > 0);
            if (plain) {
                sb.append((char) c);
            } else {
                sb.append('%').append(HEX[c >> 4]).append(HEX[c & 15]);
            }
        }
        return sb.toString();
    }

    static String decode(String enc) {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        for (int i = 0; i < enc.length(); i++) {
            char ch = enc.charAt(i);
            if (ch == '%' && i + 2 < enc.length()) {
                int hi = Character.digit(enc.charAt(i + 1), 16);
                int lo = Character.digit(enc.charAt(i + 2), 16);
                if (hi >= 0 && lo >= 0) {
                    out.write((hi << 4) | lo);
                    i += 2;
                    continue;
                }
            }
            byte[] raw = String.valueOf(ch).getBytes(UTF8);
            out.write(raw, 0, raw.length);
        }
        return new String(out.toByteArray(), UTF8);
    }

    private File fileFor(String name) {
        return new File(dir, encode(name) + EXT);
    }

    private static byte[] readAll(File f) throws IOException {
        FileInputStream in = new FileInputStream(f);
        try {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buf = new byte[8192];
            int n;
            while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
            return out.toByteArray();
        } finally {
            in.close();
        }
    }

    private static void writeAtomic(File target, byte[] data) throws IOException {
        File tmp = new File(target.getPath() + ".tmp");
        FileOutputStream out = new FileOutputStream(tmp);
        try {
            out.write(data);
            out.flush();
            out.getFD().sync();
        } finally {
            out.close();
        }
        if (!tmp.renameTo(target)) {
            target.delete();
            if (!tmp.renameTo(target)) throw new IOException("cannot replace " + target);
        }
    }

    List<Entry> loadAll() {
        List<Entry> list = new ArrayList<Entry>();
        File[] files = dir.listFiles();
        if (files == null) return list;
        for (File f : files) {
            String fn = f.getName();
            if (!fn.endsWith(EXT) || fn.length() <= EXT.length()) continue;
            try {
                String name = decode(fn.substring(0, fn.length() - EXT.length()));
                list.add(new Entry(name, new String(readAll(f), UTF8), f.lastModified()));
            } catch (IOException ignored) {
            }
        }
        return list;
    }

    void save(final String name, final String code) {
        io.execute(new Runnable() {
            @Override
            public void run() {
                try {
                    writeAtomic(fileFor(name), code.getBytes(UTF8));
                } catch (IOException ignored) {
                }
            }
        });
    }

    void delete(final String name) {
        io.execute(new Runnable() {
            @Override
            public void run() {
                fileFor(name).delete();
            }
        });
    }

    void saveDraft(final String name, final String openName, final String code) {
        io.execute(new Runnable() {
            @Override
            public void run() {
                try {
                    String head = "CM1\n" + encode(name) + "\n" + (openName == null ? "-" : "+" + encode(openName)) + "\n";
                    byte[] h = head.getBytes(UTF8);
                    byte[] c = code.getBytes(UTF8);
                    byte[] all = new byte[h.length + c.length];
                    System.arraycopy(h, 0, all, 0, h.length);
                    System.arraycopy(c, 0, all, h.length, c.length);
                    writeAtomic(draftFile, all);
                } catch (IOException ignored) {
                }
            }
        });
    }

    Draft loadDraft() {
        try {
            if (!draftFile.exists()) return null;
            String all = new String(readAll(draftFile), UTF8);
            int a = all.indexOf('\n');
            int b = a < 0 ? -1 : all.indexOf('\n', a + 1);
            int c = b < 0 ? -1 : all.indexOf('\n', b + 1);
            if (a < 0 || b < 0 || c < 0 || !all.startsWith("CM1\n")) return null;
            String name = decode(all.substring(a + 1, b));
            String open = all.substring(b + 1, c);
            return new Draft(name, open.startsWith("+") ? decode(open.substring(1)) : null, all.substring(c + 1));
        } catch (IOException e) {
            return null;
        }
    }

    void flush() {
        Future<?> f = io.submit(new Runnable() {
            @Override
            public void run() {
            }
        });
        try {
            f.get(3, TimeUnit.SECONDS);
        } catch (Exception ignored) {
        }
    }
}
