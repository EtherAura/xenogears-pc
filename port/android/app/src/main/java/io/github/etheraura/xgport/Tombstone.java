// A native crash's tombstone, read for the crash report (CrashReport, xg-wm72t): the protobuf
// Android gives an app for each of its REASON_CRASH_NATIVE exits (ApplicationExitInfo
// getTraceInputStream, Android 12 and later). What the report shows of it: the signal, its causes,
// the abort message, how long the process ran and the crashing thread's backtrace. Never its
// registers, memory, memory maps, open files or other threads.
//
// A reader of our own, with no protobuf library: the proto3 wire format (protobuf.dev,
// "Encoding"), and the field numbers of AOSP's system/core/debuggerd/proto/tombstone.proto
// (Apache License 2.0; read; only its numbers are used here). Plain Java, no Android
// classes. Anything it cannot read throws IllegalArgumentException: the report says so and goes on.
package io.github.etheraura.xgport;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

final class Tombstone {
    // message Tombstone
    private static final int TID = 6, SIGNAL = 10, ABORT_MESSAGE = 14, CAUSES = 15, THREADS = 16, UPTIME = 20;
    // message Signal
    private static final int SIGNAL_NUMBER = 1, SIGNAL_NAME = 2, SIGNAL_CODE = 3, SIGNAL_CODE_NAME = 4,
            HAS_SENDER = 5, SENDER_UID = 6, SENDER_PID = 7, HAS_FAULT_ADDRESS = 8, FAULT_ADDRESS = 9;
    // message Cause
    private static final int CAUSE_TEXT = 1;
    // map<uint32, Thread> threads: an entry per thread
    private static final int ENTRY_KEY = 1, ENTRY_VALUE = 2;
    // message Thread
    private static final int THREAD_NAME = 2, THREAD_BACKTRACE = 4, THREAD_NOTE = 7, THREAD_UNREADABLE = 9;
    // message BacktraceFrame
    private static final int FRAME_REL_PC = 1, FRAME_FUNCTION = 4, FRAME_FUNCTION_OFFSET = 5, FRAME_FILE = 6,
            FRAME_MAP_OFFSET = 7, FRAME_BUILD_ID = 8;
    // wire types
    private static final int VARINT = 0, FIXED64 = 1, BYTES = 2, FIXED32 = 5;

    private Tombstone() {
    }

    /** The tombstone's crash, as the report's lines, at most maxFrames frames of the backtrace. */
    static void describe(byte[] proto, StringBuilder out, int maxFrames) {
        Reader top = new Reader(proto, 0, proto.length);
        long tid = -1, uptime = -1;
        String abort = "";
        Reader signal = null;
        List<String> causes = new ArrayList<>();
        Reader crashing = null;
        List<Long> threadIds = new ArrayList<>();
        List<Reader> threads = new ArrayList<>();
        while (top.more()) {
            switch (top.field()) {
            case TID: tid = top.varint(); break;
            case SIGNAL: signal = top.message(); break;
            case ABORT_MESSAGE: abort = top.string(); break;
            case CAUSES: causes.add(cause(top.message())); break;
            case THREADS: {
                Reader entry = top.message();
                long key = -1;
                Reader value = null;
                while (entry.more()) {
                    switch (entry.field()) {
                    case ENTRY_KEY: key = entry.varint(); break;
                    case ENTRY_VALUE: value = entry.message(); break;
                    default: entry.skip();
                    }
                }
                threadIds.add(key);
                threads.add(value);
                break;
            }
            case UPTIME: uptime = top.varint(); break;
            default: top.skip();
            }
        }
        for (int i = 0; i < threads.size(); i++) {
            if (threadIds.get(i) == tid) crashing = threads.get(i); // the map is read whole: its order is not the proto's
        }
        if (signal != null) out.append(signal(signal)).append('\n');
        for (String cause : causes) {
            if (!cause.isEmpty()) out.append("Cause: ").append(cause).append('\n');
        }
        if (!abort.isEmpty()) out.append("Abort message: ").append(abort).append('\n');
        if (uptime >= 0) out.append("The process ran ").append(uptime).append(" s\n");
        if (crashing == null) {
            out.append("No backtrace: the tombstone has no thread ").append(tid).append('\n');
            return;
        }
        thread(crashing, tid, out, maxFrames);
    }

    private static String cause(Reader cause) {
        String text = "";
        while (cause.more()) {
            if (cause.field() == CAUSE_TEXT) text = cause.string();
            else cause.skip();
        }
        return text;
    }

    private static String signal(Reader s) {
        long number = 0, code = 0, uid = 0, pid = 0, fault = 0;
        boolean sender = false, hasFault = false;
        String name = "", codeName = "";
        while (s.more()) {
            switch (s.field()) {
            case SIGNAL_NUMBER: number = (int) s.varint(); break;
            case SIGNAL_NAME: name = s.string(); break;
            case SIGNAL_CODE: code = (int) s.varint(); break;
            case SIGNAL_CODE_NAME: codeName = s.string(); break;
            case HAS_SENDER: sender = s.varint() != 0; break;
            case SENDER_UID: uid = (int) s.varint(); break;
            case SENDER_PID: pid = (int) s.varint(); break;
            case HAS_FAULT_ADDRESS: hasFault = s.varint() != 0; break;
            case FAULT_ADDRESS: fault = s.varint(); break;
            default: s.skip();
            }
        }
        StringBuilder line = new StringBuilder("Signal ").append(number);
        if (!name.isEmpty()) line.append(" (").append(name).append(')');
        line.append(", code ").append(code);
        if (!codeName.isEmpty()) line.append(" (").append(codeName).append(')');
        if (sender) line.append(", sent by pid ").append(pid).append(" uid ").append(uid);
        if (hasFault) line.append(", fault address 0x").append(Long.toHexString(fault));
        return line.toString();
    }

    private static void thread(Reader t, long tid, StringBuilder out, int maxFrames) {
        String name = "";
        List<String> notes = new ArrayList<>();
        List<String> frames = new ArrayList<>();
        int more = 0;
        while (t.more()) {
            switch (t.field()) {
            case THREAD_NAME: name = t.string(); break;
            case THREAD_NOTE: notes.add(t.string()); break;
            case THREAD_UNREADABLE: notes.add("unreadable ELF file: " + t.string()); break;
            case THREAD_BACKTRACE:
                if (frames.size() < maxFrames) frames.add(frame(t.message(), frames.size()));
                else {
                    t.skip();
                    more++;
                }
                break;
            default: t.skip();
            }
        }
        out.append("Backtrace of the crashing thread, ").append(name.isEmpty() ? "unnamed" : name)
           .append(" (tid ").append(tid).append("):\n");
        for (String note : notes) out.append("  (").append(note).append(")\n");
        for (String frame : frames) out.append(frame).append('\n');
        if (more > 0) out.append("  ... ").append(more).append(more == 1 ? " more frame\n" : " more frames\n");
    }

    private static String frame(Reader f, int index) {
        long relPc = 0, functionOffset = 0, mapOffset = 0;
        String function = "", file = "", buildId = "";
        while (f.more()) {
            switch (f.field()) {
            case FRAME_REL_PC: relPc = f.varint(); break;
            case FRAME_FUNCTION: function = f.string(); break;
            case FRAME_FUNCTION_OFFSET: functionOffset = f.varint(); break;
            case FRAME_FILE: file = f.string(); break;
            case FRAME_MAP_OFFSET: mapOffset = f.varint(); break;
            case FRAME_BUILD_ID: buildId = f.string(); break;
            default: f.skip();
            }
        }
        // The text tombstone's frame line (debuggerd): pc is the frame's pc relative to its file.
        StringBuilder line = new StringBuilder(String.format(Locale.ROOT, "  #%02d pc %016x  ", index, relPc));
        line.append(file.isEmpty() ? "<unknown>" : file);
        if (mapOffset != 0) line.append(" (offset 0x").append(Long.toHexString(mapOffset)).append(')');
        if (!function.isEmpty()) line.append(" (").append(function).append('+').append(functionOffset).append(')');
        if (!buildId.isEmpty()) line.append(" (BuildId: ").append(buildId).append(')');
        return line.toString();
    }

    /** One message's fields in turn: field() reads a field's key, then varint(), string(), message()
     *  or skip() its value. */
    static final class Reader {
        private final byte[] data;
        private final int end;
        private int at;
        private int wire = -1;

        Reader(byte[] data, int from, int to) {
            if (from < 0 || to > data.length || from > to) throw new IllegalArgumentException("a message out of bounds");
            this.data = data;
            this.at = from;
            this.end = to;
        }

        boolean more() {
            return at < end;
        }

        /** The next field's number. */
        int field() {
            long key = raw();
            wire = (int) (key & 7);
            long number = key >>> 3;
            if (number == 0 || number > Integer.MAX_VALUE) throw new IllegalArgumentException("field number " + number);
            return (int) number;
        }

        private long raw() {
            long value = 0;
            for (int shift = 0; shift < 64; shift += 7) {
                if (at >= end) throw new IllegalArgumentException("a varint past the end");
                int b = data[at++] & 0xff;
                value |= (long) (b & 0x7f) << shift;
                if ((b & 0x80) == 0) return value;
            }
            throw new IllegalArgumentException("a varint longer than 10 bytes");
        }

        long varint() {
            want(VARINT);
            return raw();
        }

        private int length() {
            want(BYTES);
            long n = raw();
            if (n < 0 || n > end - at) throw new IllegalArgumentException("a length past the end");
            return (int) n;
        }

        String string() {
            int n = length();
            String s = new String(data, at, n, StandardCharsets.UTF_8);
            at += n;
            return s;
        }

        Reader message() {
            int n = length();
            Reader sub = new Reader(data, at, at + n);
            at += n;
            return sub;
        }

        void skip() {
            switch (wire) {
            case VARINT: raw(); break;
            case FIXED64: advance(8); break;
            case BYTES: advance(length()); break;
            case FIXED32: advance(4); break;
            default: throw new IllegalArgumentException("wire type " + wire);
            }
        }

        private void advance(int n) {
            if (n > end - at) throw new IllegalArgumentException("a value past the end");
            at += n;
        }

        private void want(int type) {
            if (wire != type) throw new IllegalArgumentException("wire type " + wire + ", not " + type);
        }
    }
}
