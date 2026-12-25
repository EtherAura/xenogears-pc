// The performance log's file (diagnostics.cpp): perf-<date>-<time>.log, its header, a row per vblank and the
// summary after the last row. No ImGui and no game code, so that its test (test/perflogtest.cpp) runs this same code.
//
// One log is open at a time, in an object of static storage. A log still open when the process ends is finished by an
// exit handler, which the first log registers: later than such an object's destructor, so it runs before it. That is
// after SDL_Quit and the GPU's shutdown (system/quit.c): nothing here calls SDL, the presenter, the timing or the GPU.

#ifndef PORT_UI_PERFLOG_H
#define PORT_UI_PERFLOG_H

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#include <string>
#include <vector>

extern "C" {
#include "system/cputime.h"
}

namespace menu {

// What the file's name and its header say.
struct PerfLogStart {
    const char* stamp; // the name's date and time
    const char* date;  // the header's
    const char* engine;
    const char* version;
    const char* settings;
    const char* kinds[CPU_KINDS]; // the timed parts' names (cpuTimingKindName), kept until the log is closed
};

struct PerfLogRow {
    CpuTimingFrame f;
    bool gpuValid;
    double gpu;
    double queue, target; // the audio output's, in ms
    int field;
    const char* mode;
};

class PerfLog {
public:
    PerfLog() = default;
    PerfLog(const PerfLog&) = delete;
    PerfLog& operator=(const PerfLog&) = delete;

    bool isOpen() const { return file_ != nullptr; }
    const std::string& path() const { return path_; }
    const std::string& name() const { return name_; } // path's last part
    uint32_t vblanks() const { return t_.vblanks; }
    // The last log's, once it is closed; empty when it could not be written whole.
    const std::vector<std::string>& summary() const { return summary_; }

    // A new file in dir with its header. The name is the stamp's, or the next free one (-2, -3...) when that file
    // exists. False: path() cannot be written, and no log is open.
    bool open(const std::string& dir, const PerfLogStart& start) {
        summary_.clear();
        t_ = Tally();
        failed_ = false;
        for (int n = 1;; n++) {
            name_ = std::string("perf-") + start.stamp + (n > 1 ? "-" + std::to_string(n) : std::string()) + ".log";
            path_ = dir + "/" + name_;
            file_ = create(path_.c_str());
            if (file_ != nullptr) break;
            if (errno != EEXIST || n == NAMES) return false;
        }
        for (int k = 0; k < CPU_KINDS; k++) kinds_[k] = start.kinds[k];
        put("# Xenogears performance log, %s: the %s engine, %s; settings %s\n", start.date, start.engine, start.version,
            start.settings);
        put("# A line per vblank. Times in ms since the vblank before (XG_CPU_TIMING's line, port/src/system/cputime.c):\n"
            "# wall, cpu (the game thread's), game (cpu less the timed parts), the timed parts (each exclusive),\n"
            "# runq (waiting for a core), idle, late (the vblank's delivery after its due time); gpu: the GPU time of\n"
            "# the passes whose results came back (about a vblank late; '-' without timestamps); queue, target: the\n"
            "# audio output's queue and target in ms; dry, cut, starved: audio events since the vblank before; field:\n"
            "# the game's field id; mode: what the game shows. The summary follows the last line.\n");
        put("vb wall cpu game");
        for (const char* kind : kinds_) put(" %s", kind);
        put(" runq idle late gpu queue target dry cut starved field mode\n");
        if (fflush(file_) != 0) failed_ = true; // a disk already full is known now, not some seconds into the log
        if (failed_) {
            fclose(file_);
            file_ = nullptr;
            return false;
        }
        open_ = this;
        if (!registered_) registered_ = atexit(finishAtExit) == 0;
        return true;
    }

    // False: the file cannot be written (this row or one before it); close it.
    bool row(const PerfLogRow& r) {
        const CpuTimingFrame& f = r.f;
        put("%u %.3f %.3f %.3f", f.vblank, f.wall, f.cpu, f.game);
        for (double ms : f.ms) put(" %.3f", ms);
        put(" %.3f %.3f %.3f", f.runq, f.idle, f.late);
        if (r.gpuValid) put(" %.3f", r.gpu);
        else put(" -");
        put(" %.1f %.1f %d %d %d %d %s\n", r.queue, r.target, f.dry, f.cut, f.starved, r.field, r.mode);
        t_.vblanks++;
        for (int k = 0; k < CPU_KINDS; k++) t_.cols[k].add(f.ms[k], f.vblank);
        t_.cols[COL_WALL].add(f.wall, f.vblank);
        t_.cols[COL_CPU].add(f.cpu, f.vblank);
        t_.cols[COL_GAME].add(f.game, f.vblank);
        t_.cols[COL_RUNQ].add(f.runq, f.vblank);
        t_.cols[COL_IDLE].add(f.idle, f.vblank);
        t_.cols[COL_LATE].add(f.late, f.vblank);
        if (r.gpuValid) t_.cols[COL_GPU].add(r.gpu, f.vblank), t_.gpuN++;
        t_.late1 += f.late > 1.0;
        t_.lateFrame += f.late > 1000.0 / 59.94;
        t_.starved += f.starved;
        t_.dry += f.dry;
        t_.cut += f.cut;
        t_.queueSum += r.queue;
        if (t_.vblanks == 1 || r.queue < t_.queueMin) t_.queueMin = r.queue;
        return !failed_;
    }

    // The summary of `seconds` seconds, and the end of the file. False: the file is not whole.
    bool close(double seconds) {
        if (file_ == nullptr) return false;
        summarize(seconds);
        for (const std::string& l : summary_) put("# summary: %s\n", l.c_str());
        // put has looked at the stream's error already: after a failed flush this one can succeed.
        if (fclose(file_) != 0) failed_ = true;
        file_ = nullptr;
        open_ = nullptr;
        if (failed_) {
            summary_.clear();
            fprintf(stderr, "diagnostics: cannot write the performance log %s\n", path_.c_str());
        } else {
            fprintf(stderr, "diagnostics: performance log %s: %u vblanks\n", path_.c_str(), t_.vblanks);
        }
        return !failed_;
    }

private:
    static constexpr int NAMES = 999; // the names tried for one stamp

    enum { COL_WALL = CPU_KINDS, COL_CPU, COL_GAME, COL_RUNQ, COL_IDLE, COL_LATE, COL_GPU, COLS };

    struct Column {
        double sum = 0, worst = 0;
        uint32_t worstVb = 0;
        void add(double v, uint32_t vb) {
            sum += v;
            if (v > worst) worst = v, worstVb = vb;
        }
    };

    struct Tally {
        uint32_t vblanks = 0, late1 = 0, lateFrame = 0;
        int starved = 0, dry = 0, cut = 0;
        double queueSum = 0, queueMin = 0;
        Column cols[COLS]; // the kinds, then wall cpu game runq idle late gpu
        uint32_t gpuN = 0;
    };

    // A file that did not exist, for writing; else nullptr and errno (EEXIST: there is one of that name).
    static FILE* create(const char* path) {
#ifdef _WIN32
        int fd = _open(path, _O_WRONLY | _O_CREAT | _O_EXCL, _S_IREAD | _S_IWRITE);
        if (fd < 0) return nullptr;
        FILE* f = _fdopen(fd, "w");
        if (f == nullptr) _close(fd);
#else
        int fd = ::open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
        if (fd < 0) return nullptr;
        FILE* f = fdopen(fd, "w");
        if (f == nullptr) ::close(fd);
#endif
        return f;
    }

    // Every write to the file. After a failed one nothing more goes into it: no text after a gap.
    __attribute__((format(printf, 2, 3))) void put(const char* fmt, ...) {
        if (failed_) return;
        va_list ap;
        va_start(ap, fmt);
        int n = vfprintf(file_, fmt, ap);
        va_end(ap);
        if (n < 0 || ferror(file_)) failed_ = true;
    }

    void summarize(double seconds) {
        std::vector<std::string>& out = summary_;
        out.clear();
        char line[1024];
        uint32_t n = t_.vblanks;
        snprintf(line, sizeof(line), "%u vblanks in %.1f s (%.2f a second)", n, seconds, seconds > 0 ? n / seconds : 0.0);
        out.push_back(line);
        if (n == 0) return;
        auto col = [](const char* name, const Column& c, uint32_t count) {
            char part[96];
            snprintf(part, sizeof(part), " %s %.3f/%.3f", name, count ? c.sum / count : 0.0, c.worst);
            return std::string(part);
        };
        const Column* cols = t_.cols;
        std::string a = "mean/worst ms:";
        a += col("wall", cols[COL_WALL], n) + col("cpu", cols[COL_CPU], n) + col("game", cols[COL_GAME], n);
        if (t_.gpuN) a += col("gpu", cols[COL_GPU], t_.gpuN);
        a += col("idle", cols[COL_IDLE], n) + col("runq", cols[COL_RUNQ], n);
        out.push_back(a);
        std::string b = "parts:";
        for (int k = 0; k < CPU_KINDS; k++)
            if (cols[k].worst > 0) b += col(kinds_[k], cols[k], n);
        out.push_back(b);
        snprintf(line, sizeof(line), "slowest vblank %u (wall %.3f ms); late vblanks: %u by more than 1 ms, %u by more "
                 "than a frame (worst %.3f ms at vblank %u)", cols[COL_WALL].worstVb, cols[COL_WALL].worst, t_.late1,
                 t_.lateFrame, cols[COL_LATE].worst, cols[COL_LATE].worstVb);
        out.push_back(line);
        snprintf(line, sizeof(line), "audio: %d underruns, %d dry pushes, %d cuts; queue mean %.1f ms, least %.1f ms",
                 t_.starved, t_.dry, t_.cut, t_.queueSum / n, t_.queueMin);
        out.push_back(line);
    }

    // The process ends with a log open. SDL's clock is gone by then: the seconds are the rows' own.
    static void finishAtExit() {
        if (open_ != nullptr) open_->close(open_->t_.cols[COL_WALL].sum * 1e-3);
    }

    inline static PerfLog* open_ = nullptr; // the log that is open, for finishAtExit
    inline static bool registered_ = false;

    FILE* file_ = nullptr;
    bool failed_ = false; // a write of this log failed
    std::string path_, name_;
    const char* kinds_[CPU_KINDS] = {};
    Tally t_;
    std::vector<std::string> summary_;
};

} // namespace menu

#endif
