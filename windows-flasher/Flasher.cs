using System;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;

namespace HeartbeatFlasher
{
    /// <summary>Runs esptool to put the firmware on a board.</summary>
    class Flasher
    {
        public Action<string> Log = line => { };
        public Action<string, int> Progress = (what, percent) => { };     // percent -1: no telling

        // For the tests, which use an emulated ESP32: it's already in download mode, and can't change speed
        public bool Emulated;

        public void Install(Firmware firmware, string port, bool keepSettings, Battery battery)
        {
            int noteAddress = battery.Changes ? firmware.NoteAddress() : 0;
            var pieces = firmware.Pieces(keepSettings);
            Progress("Getting Espressif's flashing tool...", -1);
            string esptool = Esptool.Find(p => Progress("Downloading Espressif's flashing tool (only the first time)...", p));
            string folder = Path.Combine(Path.GetTempPath(), "heartbeat-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(folder);
            try
            {
                string files = "";
                foreach (var p in pieces)
                {
                    string file = Path.Combine(folder, p.Address.ToString("x") + ".bin");
                    File.WriteAllBytes(file, firmware.Data.Skip(p.Address).Take(p.Length).ToArray());
                    files += " 0x" + p.Address.ToString("x") + " \"" + file + "\"";
                }
                if (battery.Changes)
                {
                    string file = Path.Combine(folder, "battery.bin");
                    File.WriteAllBytes(file, battery.Note());
                    files += " 0x" + noteAddress.ToString("x") + " \"" + file + "\"";
                }
                Run(esptool, port, " write-flash" + (keepSettings ? "" : " --erase-all") + files, "Hash of data verified", firmware.Data.Length);
            }
            finally { try { Directory.Delete(folder, true); } catch (IOException) { } catch (UnauthorizedAccessException) { } }
        }

        /// <summary>Wipes the whole flash, so nothing that was on the board can get in the way of a new install.</summary>
        public void Erase(string port)
        {
            Progress("Getting Espressif's flashing tool...", -1);
            string esptool = Esptool.Find(p => Progress("Downloading Espressif's flashing tool (only the first time)...", p));
            Run(esptool, port, " erase-flash", "Flash memory erased successfully", 1);
        }

        void Run(string esptool, string port, string command, string success, int size)
        {
            if (Emulated) { Try(esptool, Options(port, 115200, "no-reset", "no-reset") + command, success, size); return; }
            // First without a reset, which would take a board that's already in bootloader mode out of it. That
            // takes two seconds when it isn't.
            try { Try(esptool, Options(port, 460800, "no-reset") + " --connect-attempts 2" + command, success, size); return; }
            catch (Silent) { Log("It isn't in bootloader mode yet: resetting it into that."); }
            catch (Garbled) { Log("Resetting it."); }
            try { Try(esptool, Options(port, 460800) + command, success, size); }
            catch (Garbled)
            {
                Log("Trying again, slower.");
                Try(esptool, Options(port, 115200) + command, success, size);
            }
        }

        // Stub version 1 is the helper program esptool has loaded into ESP32s for years. The newer one doesn't
        // run in the emulator, so it couldn't be tested here.
        static string Options(string port, int baud, string before = "default-reset", string after = "hard-reset") =>
            "--chip esp32 --stub-version 1 --port " + port + " --baud " + baud + " --before " + before + " --after " + after;

        /// <summary>The connection was found but broke down: worth another go at a lower speed.</summary>
        class Garbled : Problem
        {
            public Garbled() : base("The connection to the board broke off. Try another USB cable or port, then try again. The board isn't harmed.") { }
        }

        /// <summary>There's a port, but no answer from a bootloader.</summary>
        class Silent : Problem
        {
            public Silent() : base("The board didn't answer. Hold its BOOT button (on the back), try again, and let go once it gets going.") { }
        }

        void Try(string esptool, string arguments, string success, int size)
        {
            Progress("Connecting to the board...", -1);
            Log("esptool " + arguments);
            var all = new StringBuilder();
            var start = new ProcessStartInfo(esptool, arguments)
            {
                UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true,
                StandardOutputEncoding = Encoding.UTF8, StandardErrorEncoding = Encoding.UTF8,
            };
            start.EnvironmentVariables["PYTHONUTF8"] = "1";
            start.EnvironmentVariables["NO_COLOR"] = "1";
            start.EnvironmentVariables["COLUMNS"] = "200";
            int lastPercent = -1;
            DataReceivedEventHandler line = (s, e) =>
            {
                if (string.IsNullOrWhiteSpace(e.Data)) return;
                var at = Regex.Match(e.Data, @"Writing at 0x([0-9a-fA-F]+)");
                if (at.Success)
                {
                    int percent = (int)Math.Min(100, long.Parse(at.Groups[1].Value, NumberStyles.HexNumber) * 100 / size);
                    if (percent == lastPercent) return;
                    lastPercent = percent;
                    Progress("Installing...", percent);
                    return;
                }
                if (e.Data.Contains("Erasing flash")) Progress("Erasing...", -1);
                lock (all) all.AppendLine(e.Data);
                Log(e.Data.TrimEnd());
            };
            using (var p = new Process { StartInfo = start })
            {
                p.OutputDataReceived += line;
                p.ErrorDataReceived += line;
                p.Start();
                p.BeginOutputReadLine();
                p.BeginErrorReadLine();
                p.WaitForExit();
                Log("esptool finished with code " + p.ExitCode);
                string said;
                lock (all) said = all.ToString();
                if (p.ExitCode == 0 && said.Contains(success)) return;
                throw Explain(said);
            }
        }

        public static Problem Explain(string said)
        {
            bool Has(string s) => said.IndexOf(s, StringComparison.OrdinalIgnoreCase) >= 0;
            // Windows' error numbers, since its messages come in every language: 2 no such port, 22 and 31 it stopped
            // answering, 433 it's gone. Seen with a board whose chip does USB itself: it drops off when it's reset.
            if (Has("FileNotFoundError") || Regex.IsMatch(said, @"Error\((13|22), .*, (22|31|433)\)"))
                return new Problem("The board disconnected from USB. Unplug it, plug it back in and try again, with another cable if you have one. If it keeps happening, this may not be the sensor: some other boards drop off USB when they're reset.");
            if (Has("port is busy") || Has("Access is denied") || Has("PermissionError") || Has("Could not open"))
                return new Problem("Another program is using the board. Close anything that shows its serial output (PlatformIO, Arduino, PuTTY) and try again.");
            if (Has("Failed to connect"))
                return new Silent();
            if (Has("This chip is") || Has("not ESP32"))
                return new Problem("This is another kind of board: its chip isn't the original ESP32 that the sensor has, so the firmware can't run on it. Nothing was changed on it.");
            return new Garbled();
        }
    }
}
