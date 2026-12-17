package com.catherine.port;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

// Android's report of a native crash (ApplicationExitInfo trace, Android 12+): a tombstone in protobuf
// (system/core/debuggerd/proto/tombstone.proto). Turned into text for the game's log: the signal, the crashing
// thread's backtrace with function names, the other threads' top frames and the process's last log lines.
final class Tombstone {
    private Tombstone() {}

    static final class Pb {
        final byte[] b;
        int p;
        final int end;
        int tag, wire, start, len;
        long value;

        Pb(byte[] b, int start, int end) { this.b = b; this.p = start; this.end = end; }

        long varint() {
            long v = 0;
            for (int shift = 0; p < end && shift < 64; shift += 7) {
                int x = b[p++] & 0xff;
                v |= (long) (x & 0x7f) << shift;
                if (x < 0x80) break;
            }
            return v;
        }

        long fixed(int bytes) {
            long v = 0;
            for (int i = 0; i < bytes && p < end; i++) v |= (long) (b[p++] & 0xff) << (8 * i);
            return v;
        }

        boolean next() {
            if (p >= end) return false;
            long key = varint();
            tag = (int) (key >>> 3);
            wire = (int) (key & 7);
            switch (wire) {
                case 0: value = varint(); break;
                case 1: value = fixed(8); break;
                case 2: len = (int) varint(); start = p; p += len; if (len < 0 || p > end) return false; break;
                case 5: value = fixed(4); break;
                default: return false;
            }
            return true;
        }

        String str() { return new String(b, start, len, StandardCharsets.UTF_8); }
        Pb sub() { return new Pb(b, start, start + len); }
    }

    static final class Frame { long relPc; String function = "", file = ""; long offset; }
    static final class Thread { long id; String name = ""; final List<Frame> frames = new ArrayList<>(); }

    static Frame frame(Pb m) {
        Frame f = new Frame();
        while (m.next()) {
            if (m.tag == 1 && m.wire == 0) f.relPc = m.value;
            else if (m.tag == 4 && m.wire == 2) f.function = m.str();
            else if (m.tag == 5 && m.wire == 0) f.offset = m.value;
            else if (m.tag == 6 && m.wire == 2) f.file = m.str();
        }
        return f;
    }

    static Thread thread(Pb m) {
        Thread t = new Thread();
        while (m.next()) {
            if (m.tag == 1 && m.wire == 0) t.id = m.value;
            else if (m.tag == 2 && m.wire == 2) t.name = m.str();
            else if (m.tag == 4 && m.wire == 2) t.frames.add(frame(m.sub()));
        }
        return t;
    }

    static void frames(StringBuilder out, Thread t, int max) {
        for (int i = 0; i < t.frames.size() && i < max; i++) {
            Frame f = t.frames.get(i);
            out.append(String.format("    #%02d pc %016x  %s", i, f.relPc, f.file));
            if (!f.function.isEmpty()) out.append(" (").append(f.function).append("+").append(f.offset).append(')');
            out.append('\n');
        }
    }

    static String describe(byte[] data) {
        StringBuilder out = new StringBuilder("--- Android's native crash report ---\n");
        try {
            Pb m = new Pb(data, 0, data.length);
            long tid = -1;
            List<Thread> threads = new ArrayList<>();
            List<String> logs = new ArrayList<>();
            while (m.next()) {
                if (m.tag == 6 && m.wire == 0) tid = m.value;
                else if (m.tag == 10 && m.wire == 2) {
                    Pb sig = m.sub();
                    String name = "", code = "";
                    long fault = 0;
                    boolean hasFault = false;
                    while (sig.next()) {
                        if (sig.tag == 2 && sig.wire == 2) name = sig.str();
                        else if (sig.tag == 4 && sig.wire == 2) code = sig.str();
                        else if (sig.tag == 8 && sig.wire == 0) hasFault = sig.value != 0;
                        else if (sig.tag == 9 && sig.wire == 0) fault = sig.value;
                    }
                    out.append("signal ").append(name).append(" (").append(code).append(")");
                    if (hasFault) out.append(String.format(", fault address 0x%x", fault));
                    out.append('\n');
                } else if (m.tag == 14 && m.wire == 2 && m.len > 0) out.append("abort message: ").append(m.str()).append('\n');
                else if (m.tag == 15 && m.wire == 2) {
                    Pb cause = m.sub();
                    while (cause.next()) if (cause.tag == 1 && cause.wire == 2) out.append("cause: ").append(cause.str()).append('\n');
                } else if (m.tag == 16 && m.wire == 2) {
                    Pb entry = m.sub();
                    while (entry.next()) if (entry.tag == 2 && entry.wire == 2) threads.add(thread(entry.sub()));
                } else if (m.tag == 18 && m.wire == 2) {
                    Pb buffer = m.sub();
                    while (buffer.next()) {
                        if (buffer.tag != 2 || buffer.wire != 2) continue;
                        Pb line = buffer.sub();
                        String time = "", tag = "", text = "";
                        long priority = 0;
                        while (line.next()) {
                            if (line.tag == 1 && line.wire == 2) time = line.str();
                            else if (line.tag == 4 && line.wire == 0) priority = line.value;
                            else if (line.tag == 5 && line.wire == 2) tag = line.str();
                            else if (line.tag == 6 && line.wire == 2) text = line.str();
                        }
                        logs.add(time + " " + "??VDIWEF".charAt((int) Math.min(priority, 7)) + " " + tag + ": " + text.trim());
                    }
                }
            }
            for (Thread t : threads) {
                if (t.id != tid) continue;
                out.append("crashing thread ").append(t.id).append(" \"").append(t.name).append("\":\n");
                frames(out, t, 64);
            }
            out.append("other threads (top frames):\n");
            for (Thread t : threads) {
                if (t.id == tid) continue;
                out.append("  ").append(t.id).append(" \"").append(t.name).append("\"\n");
                frames(out, t, 4);
            }
            if (!logs.isEmpty()) {
                out.append("last log lines:\n");
                for (int i = Math.max(0, logs.size() - 80); i < logs.size(); i++) out.append("  ").append(logs.get(i)).append('\n');
            }
        } catch (Throwable e) {
            out.append("(could not read the report: ").append(e).append(")\n");
        }
        if (out.length() > 300000) out.setLength(300000);
        return out.append("--- end of Android's crash report ---\n").toString();
    }
}
