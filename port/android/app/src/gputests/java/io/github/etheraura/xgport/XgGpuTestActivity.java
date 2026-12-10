// The GPU tests on a phone (tools/build_android.sh --gpu-tests, a debug build only): Firebase Test
// Lab's game loop starts this activity (tools/android_testlab_check.py --gpu-tests), which runs
// the port's GPU test programs packed in the app's library folder as libxgtest_<name>.so, each in
// a process of its own as from a shell (no Java there: the tests answer SDL's path questions
// themselves, port/src/gpu/test/testclock.c), and logs every line they print under the tag
// "xg-gputest". No disc: the tests draw their own primitives, through the same pipelines and
// shaders the game draws with. Each scenario (the intent's "scenario") runs every test once:
//   1  robust buffer and image access off (XG_VK_ROBUST=0): an out-of-bounds read faults where
//      the driver does not forgive it (Mali-G715 lost the device: GitHub #16, xg-6av1o)
//   2  robust access as the game sets it for the device (Mali: buffers on)
// The summary goes to the file Test Lab passes as the intent's data, and the activity ends.
package io.github.etheraura.xgport;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.util.Log;
import android.view.WindowManager;
import android.widget.TextView;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.TimeUnit;

public class XgGpuTestActivity extends Activity {
    static final String TAG = "xg-gputest";
    static final String TEST_LOOP = "com.google.intent.action.TEST_LOOP";
    static final long TEST_SECONDS = 900;

    // Each test and its arguments as tools/port_tests.py runs it ("{dir}": a folder of its own): those
    // that draw without a window, as a process apart from the activity has none.
    static final String[][] TESTS = {
        {"gputest", "{dir}"},
        {"orderedgputest"},
        {"textureedgetest"},
        {"verticaltest"},
        {"distortiontest"},
        {"transitiontest", "{dir}"},
        {"cpueffecttest"},
        {"pipelinecachegputest", "{dir}"},
        {"driverfiltergputest", "{dir}"},
    };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        Intent intent = getIntent();
        if (!TEST_LOOP.equals(intent.getAction())) {
            finish();
            return;
        }
        int scenario = intent.getIntExtra("scenario", 1);
        Uri results = intent.getData();
        TextView text = new TextView(this);
        text.setText("GPU tests: scenario " + scenario);
        setContentView(text);
        new Thread(() -> {
            String summary = runScenario(scenario);
            writeResults(results, summary);
            runOnUiThread(this::finish);
        }, "xg-gputest").start();
    }

    String runScenario(int scenario) {
        String robust;
        if (scenario == 1) {
            robust = "0";
        } else if (scenario == 2) {
            robust = null;
        } else {
            Log.e(TAG, "scenario " + scenario + ": no such scenario (1: robust access off, 2: as the game sets it)");
            return "{\"scenario\": " + scenario + ", \"error\": \"no such scenario\"}";
        }
        Log.i(TAG, "scenario " + scenario + ": robust access " + (robust == null ? "as the game sets it" : "off (XG_VK_ROBUST=0)"));
        String libDir = getApplicationInfo().nativeLibraryDir;
        File root = new File(getFilesDir(), "gputests/scenario-" + scenario);
        List<String> passed = new ArrayList<>();
        List<String> failed = new ArrayList<>();
        StringBuilder json = new StringBuilder("{\"scenario\": " + scenario + ", \"tests\": {");
        for (String[] test : TESTS) {
            File program = new File(libDir, "libxgtest_" + test[0] + ".so");
            if (!program.isFile()) {
                continue;
            }
            File dir = new File(root, test[0]);
            deleteTree(dir);
            dir.mkdirs();
            List<String> cmd = new ArrayList<>();
            cmd.add(program.getPath());
            for (int i = 1; i < test.length; i++) {
                cmd.add(test[i].replace("{dir}", dir.getPath()));
            }
            long start = System.nanoTime();
            String outcome = runTest(test[0], cmd, libDir, dir, robust);
            double seconds = (System.nanoTime() - start) / 1e9;
            Log.i(TAG, test[0] + ": " + outcome + String.format(Locale.ROOT, " (%.1f s)", seconds));
            (outcome.equals("exit 0") ? passed : failed).add(test[0]);
            if (passed.size() + failed.size() > 1) {
                json.append(", ");
            }
            json.append("\"").append(test[0]).append("\": {\"outcome\": \"").append(outcome)
                .append("\", \"seconds\": ").append(String.format(Locale.ROOT, "%.1f", seconds)).append("}");
        }
        Log.i(TAG, "scenario " + scenario + ": " + passed.size() + " passed, " + failed.size() + " failed"
            + (failed.isEmpty() ? "" : ": " + String.join(" ", failed)));
        return json.append("}}").toString();
    }

    // One test program in a process of its own, its output logged line by line.
    static String runTest(String name, List<String> cmd, String libDir, File dir, String robust) {
        ProcessBuilder pb = new ProcessBuilder(cmd).directory(dir).redirectErrorStream(true);
        Map<String, String> env = pb.environment();
        env.put("LD_LIBRARY_PATH", libDir);
        env.put("XG_DATA_DIR", new File(dir, "data").getPath());
        env.put("XG_SETTINGS", "none");
        env.put("XG_HEADLESS", "1");
        env.put("SDL_VIDEO_DRIVER", "offscreen");
        env.put("SDL_AUDIO_DRIVER", "dummy");
        env.put("SDL_VULKAN_LIBRARY", "libvulkan.so");
        env.put("SDL_APP_NAME", "xgtest");
        env.put("SDL_APP_ID", "xg.test");
        env.put("XG_VK_PIPELINE_CACHE", "none");
        if (robust != null) {
            env.put("XG_VK_ROBUST", robust);
        }
        Process p;
        try {
            p = pb.start();
        } catch (Exception e) {
            return "not started: " + e;
        }
        Thread reader = new Thread(() -> {
            try (BufferedReader r = new BufferedReader(new InputStreamReader(p.getInputStream(), StandardCharsets.UTF_8))) {
                String line;
                while ((line = r.readLine()) != null) {
                    Log.i(TAG, name + ": " + line);
                }
            } catch (Exception e) {
                Log.w(TAG, name + ": output: " + e);
            }
        });
        reader.start();
        try {
            if (!p.waitFor(TEST_SECONDS, TimeUnit.SECONDS)) {
                p.destroyForcibly();
                reader.join(5000);
                return "timed out after " + TEST_SECONDS + " s";
            }
            reader.join(5000);
            return "exit " + p.exitValue();
        } catch (InterruptedException e) {
            p.destroyForcibly();
            return "interrupted";
        }
    }

    void writeResults(Uri results, String summary) {
        if (results == null) {
            return;
        }
        try (ParcelFileDescriptor fd = getContentResolver().openFileDescriptor(results, "w");
             FileOutputStream out = new FileOutputStream(fd.getFileDescriptor())) {
            out.write(summary.getBytes(StandardCharsets.UTF_8));
        } catch (Exception e) {
            Log.w(TAG, "results: " + e);
        }
    }

    static void deleteTree(File f) {
        File[] children = f.listFiles();
        if (children != null) {
            for (File c : children) {
                deleteTree(c);
            }
        }
        f.delete();
    }
}
