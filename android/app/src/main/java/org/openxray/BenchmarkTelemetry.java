package org.openxray;

import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.os.BatteryManager;
import android.os.Build;
import android.os.PowerManager;
import android.util.Log;
import java.io.BufferedWriter;
import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Locale;

/** Slow, read-only device sampling; no frequency or power setting is changed. */
final class BenchmarkTelemetry implements AutoCloseable
{
    private volatile boolean running = true;
    private final Thread worker;

    BenchmarkTelemetry(Context context, File directory)
    {
        Context app = context.getApplicationContext();
        worker = new Thread(() -> sample(app, directory), "CoPVR-device-profile");
        worker.start();
    }

    private void sample(Context context, File directory)
    {
        try (BufferedWriter out = Files.newBufferedWriter(new File(directory, "device.csv").toPath(), StandardCharsets.UTF_8))
        {
            out.write("monotonic_ms,thermal_status,battery_percent,battery_temperature_c,charging,plugged\n");
            PowerManager power = (PowerManager) context.getSystemService(Context.POWER_SERVICE);
            while (running)
            {
                double monotonicMs = System.nanoTime() / 1000000.0;
                String thermal = "";
                if (Build.VERSION.SDK_INT >= 29 && power != null)
                {
                    try { thermal = Integer.toString(power.getCurrentThermalStatus()); }
                    catch (RuntimeException unavailable) { /* Leave unavailable measurements blank. */ }
                }
                Intent battery = context.registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
                String percent = "", temperature = "", charging = "", plugged = "";
                if (battery != null)
                {
                    int level = battery.getIntExtra(BatteryManager.EXTRA_LEVEL, -1);
                    int scale = battery.getIntExtra(BatteryManager.EXTRA_SCALE, -1);
                    if (level >= 0 && scale > 0) percent = String.format(Locale.ROOT, "%.1f", level * 100.0 / scale);
                    if (battery.hasExtra(BatteryManager.EXTRA_TEMPERATURE))
                        temperature = String.format(Locale.ROOT, "%.1f", battery.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, 0) / 10.0);
                    int status = battery.getIntExtra(BatteryManager.EXTRA_STATUS, -1);
                    if (status >= 0) charging = status == BatteryManager.BATTERY_STATUS_CHARGING || status == BatteryManager.BATTERY_STATUS_FULL ? "1" : "0";
                    if (battery.hasExtra(BatteryManager.EXTRA_PLUGGED))
                        plugged = Integer.toString(battery.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0));
                }
                out.write(String.format(Locale.ROOT, "%.3f,%s,%s,%s,%s,%s\n", monotonicMs, thermal, percent, temperature, charging, plugged));
                out.flush();
                Thread.sleep(5000);
            }
        }
        catch (InterruptedException stopped)
        {
            Thread.currentThread().interrupt();
        }
        catch (Exception failure)
        {
            Log.w("OpenXRay", "Device telemetry unavailable: " + failure.getMessage());
        }
    }

    @Override public void close()
    {
        running = false;
        worker.interrupt();
    }
}
