using System;
using System.Diagnostics;
using System.IO;
using System.IO.Ports;
using System.Net.Sockets;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;

namespace HeartbeatFlasher
{
    /// <summary>What a check found: in plain words, and if all of it is fine.</summary>
    sealed class Health
    {
        public bool Good;
        public string Text;
    }

    /// <summary>
    /// Asks a sensor over USB how it's doing. The firmware answers "status" (see handleSerial in src/main.cpp).
    /// It only reports what the sensor can really tell: it can't know if its own screen shows a picture.
    /// </summary>
    sealed class Checker
    {
        public Action<string> Log = line => { };
        public Action<string, int> Progress = (what, percent) => { };
        public bool Emulated;       // for the tests: the port is a socket, and the board can't be reset

        SerialPort serial;
        TcpClient socket;
        readonly StringBuilder heard = new StringBuilder();

        /// <summary>newest: the newest version there is, or null if that isn't known.</summary>
        public Health Check(string port, string newest)
        {
            Progress("Asking the sensor how it's doing...", -1);
            try
            {
                Open(port);
                try { return Ask(newest); }
                finally { Log("The board said:\r\n" + Printable(heard.ToString())); Close(); }
            }
            catch (UnauthorizedAccessException e) { Log(e.Message); throw Flasher.Explain("Access is denied"); }
            catch (Exception e) when (e is IOException || e is InvalidOperationException || e is SocketException) { Log(e.Message); throw Flasher.Explain("FileNotFoundError"); }
        }

        Health Ask(string newest)
        {
            Listen(Emulated ? 5 : 1.5);
            var status = Status(4);
            if (status == null && !Emulated)
            {
                Log("No answer: restarting the board.");
                serial.RtsEnable = true;
                Thread.Sleep(100);
                serial.RtsEnable = false;
                Listen(1);
                status = Status(4);
            }
            if (status == null) return new Health { Text = Silence(heard.ToString()) };
            // The radar gets some time after a start
            for (int i = 0; i < 6 && status.Groups["radar"].Value != "OK"; i++) { Thread.Sleep(1000); status = Status(4) ?? status; }
            if (status.Groups["radar"].Value != "OK") return Describe(status, 0, 0, newest);
            // What the radar does now, not on average since the sensor was switched on
            var clock = Stopwatch.StartNew();
            Thread.Sleep(3000);
            var later = Status(4) ?? status;
            double seconds = clock.Elapsed.TotalSeconds;
            return Describe(later, (Number(later, "all") - Number(status, "all")) / seconds, (Number(later, "bad") - Number(status, "bad")) / seconds, newest);
        }

        static long Number(Match m, string name) => long.Parse(m.Groups[name].Value);

        // An empty board, bootloader mode
        static readonly Regex Hopeless = new Regex(@"(invalid header[^\n]*\s+){3}|waiting for download");

        static readonly Regex Answer = new Regex(@"Version (?<version>\d+\.\d+\.\d+), running (?<seconds>\d+) s[^\n]*\n" +
            @"Radar (?<radar>OK|not connected), [\d.]+ reports/s, (?<all>\d+) so far, (?<bad>\d+) bad[^\n]*SD card (?<card>\w+)\.");

        /// <summary>For the pictures of the window.</summary>
        public static Health Example(bool radar, string version) => Describe(Answer.Match("Version " + version + ", running 9 s\nRadar " +
            (radar ? "OK" : "not connected") + ", 0.0 reports/s, 90 so far, 0 bad, SD card none."), 10, 0, version);

        /// <summary>Hears what the board says by itself, for so many seconds.</summary>
        void Listen(double seconds)
        {
            var until = DateTime.UtcNow.AddSeconds(seconds);
            while (DateTime.UtcNow < until && !Starting) { Thread.Sleep(50); heard.Append(Read()); }
        }

        /// <summary>It's been switched on or restarted, and the firmware isn't up yet.</summary>
        bool Starting
        {
            get
            {
                string s = heard.ToString();
                return s.LastIndexOf("rst:0x", StringComparison.Ordinal) > s.LastIndexOf("Ready.", StringComparison.Ordinal);
            }
        }

        /// <summary>
        /// Asks until there's a whole answer, for so many seconds. Null if there's none. A board that's starting
        /// gets 15 seconds to finish that first: text sent to it before it's up crashes ESP32 programs in the
        /// emulator on Windows, any program, so this doesn't take the chance on a real one.
        /// </summary>
        Match Status(double seconds)
        {
            var patience = DateTime.UtcNow.AddSeconds(15);
            while (Starting && DateTime.UtcNow < patience)
            {
                Thread.Sleep(50);
                heard.Append(Read());
                if (Hopeless.IsMatch(heard.ToString())) return null;
            }
            heard.Append(Read());       // late answers to an earlier question
            int from = heard.Length;
            var until = DateTime.UtcNow.AddSeconds(seconds);
            var askAgain = DateTime.MinValue;
            while (DateTime.UtcNow < until)
            {
                if (DateTime.UtcNow > askAgain) { Write("status\n"); askAgain = DateTime.UtcNow.AddSeconds(1.5); }
                Thread.Sleep(50);
                heard.Append(Read());
                if (heard.Length > 200000) { heard.Remove(0, 100000); from = 0; }     // something that never stops talking
                var m = Answer.Match(heard.ToString(from, heard.Length - from));
                if (m.Success) return m;
            }
            return null;
        }

        /// <summary>What a status answer means. good, bad: radar reports a second that arrive whole, and damaged.</summary>
        static Health Describe(Match m, double good, double bad, string newest)
        {
            string version = m.Groups["version"].Value;
            bool radar = m.Groups["radar"].Value == "OK", clean = bad < 1 || bad * 5 < good;
            return new Health
            {
                Good = radar && clean,
                Text = "The sensor is running, with version " + version + (newest == null ? "." : newest == version ? ", the newest one." : ". The newest one is " + newest + ": click Install to update it.") +
                    "\nRadar: " + (!radar ? "NOT answering. Check its 4 wires: 5V, GND, the radar's TX to IO27, and its RX to IO22."
                        : !clean ? "answering, but many of its reports arrive damaged. Check its wires, and keep them short."
                        : "answering, about " + good.ToString("0") + " reports a second.") +
                    "\nSD card: " + (m.Groups["card"].Value == "OK" ? "found." : m.Groups["card"].Value == "none" ? "none found. That's fine, it's optional." : "found, but it can't be used. It has to be FAT32.") +
                    "\nScreen: only you can see that. It should show the radar, or the first steps on a new sensor.",
            };
        }

        /// <summary>What it means when there's no answer, going by what the board did say.</summary>
        public static string Silence(string said)
        {
            if (said.Contains("Guru Meditation") || said.Contains("abort()") || Regex.Matches(said, "Human Detector \\d").Count > 2)
                return "The sensor's firmware starts, but crashes. Choose Fresh install and click Install. If it still does that, the board may be faulty, or get too little power.";
            if (said.Contains("waiting for download"))
                return "The board is in bootloader mode, so its firmware isn't running. Unplug it and plug it back in without holding BOOT, then check again.";
            if (said.Contains("invalid header") || said.Contains("No bootable app"))
                return "There's no firmware on this board. Click Install.";
            if (said.Contains("Human Detector "))
                return "The sensor starts, but doesn't answer. Unplug it, plug it back in and check again.";
            if (Regex.IsMatch(said, "[ -~]{12}"))
                return "The board works, but there's something else on it than the sensor's firmware. Click Install to put that on.";
            return "Nothing came back from the board. Unplug it, plug it back in and check again. If the firmware was never installed, click Install.";
        }

        static string Printable(string s) => Regex.Replace(s.Length > 6000 ? s.Substring(s.Length - 6000) : s, @"[^\r\n -~]", "?").Trim().Replace("\r", "").Replace("\n", "\r\n");

        void Open(string port)
        {
            if (Emulated) { var at = new Uri(port); socket = new TcpClient(at.Host, at.Port); return; }
            // Both lines off: together they'd restart the board, or put it in bootloader mode
            serial = new SerialPort(port, 115200) { DtrEnable = false, RtsEnable = false, WriteTimeout = 2000, Encoding = Encoding.GetEncoding(28591) };
            serial.Open();
        }

        string Read()
        {
            if (serial != null) return serial.ReadExisting();
            var buffer = new byte[socket.Available];
            return Encoding.GetEncoding(28591).GetString(buffer, 0, buffer.Length == 0 ? 0 : socket.GetStream().Read(buffer, 0, buffer.Length));
        }

        void Write(string text)
        {
            if (serial == null) { socket.GetStream().Write(Encoding.ASCII.GetBytes(text), 0, text.Length); return; }
            try { serial.Write(text); } catch (TimeoutException) { }
        }

        void Close()
        {
            try { serial?.Close(); } catch (IOException) { }      // unplugged
            socket?.Close();
        }
    }
}
