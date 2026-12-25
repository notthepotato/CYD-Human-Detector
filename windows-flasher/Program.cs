using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Windows.Forms;

namespace HeartbeatFlasher
{
    static class Program
    {
        [STAThread]
        static int Main(string[] args)
        {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            if (args.Length == 0) { Application.Run(new MainForm()); return 0; }
            if (args[0] == "--pictures" && args.Length == 2) { MainForm.SavePictures(args[1]); return 0; }
            if (args[0] == "--test-window" && args.Length == 4) { Downloads.Folder = args[3]; return MainForm.TestInstall(args[1], args[2]); }
            if (args[0] == "--test-explain" && args.Length == 3) { File.WriteAllText(args[2], Flasher.Explain(File.ReadAllText(args[1])).Message); return 0; }
            if (args[0] == "--test-boards" && args.Length == 3)
            {
                // Each line: id|name|error code, or just a port
                var lines = File.ReadAllLines(args[1]).Select(l => l.Split('|')).ToList();
                var list = Board.Sort(lines.Where(l => l.Length == 3), lines.Where(l => l.Length == 1).Select(l => l[0]), out string missing);
                File.WriteAllText(args[2], string.Join("\n", list.Select(b => b.Name + (b.Likely ? " [likely]" : "") + (b.BuiltIn ? " [built in]" : ""))) + "\nmissing: " + missing);
                return 0;
            }
            if (args[0] == "--test-lists" && args.Length == 2) return MainForm.TestLists(args[1]);
            return Automatic(new Queue<string>(args));
        }

        /// <summary>
        /// The same without the window:
        ///   Heartbeat-Flasher.exe --port COM5 [--fresh] [--log FILE]
        ///   Heartbeat-Flasher.exe --port COM5 --check           (asks the sensor how it's doing; 0 if all is fine)
        ///   Heartbeat-Flasher.exe --port COM5 --erase-only      (wipes the board, installs nothing)
        ///       [--battery leave|none|pack|cell|custom:FULL,EMPTY,R1,R2]   (volts, volts, kOhm, kOhm)
        /// For the tests: --emulated (see Flasher.cs), --folder (where downloads are kept).
        /// </summary>
        static int Automatic(Queue<string> left)
        {
            string log = null, port = null;
            bool erase = false, eraseOnly = false, check = false;
            var battery = Battery.Leave;
            var flasher = new Flasher();
            Action<string> say = line => { if (log != null) lock (flasher) File.AppendAllText(log, line + "\r\n"); };
            try
            {
                while (left.Count > 0)
                    switch (left.Dequeue())
                    {
                        case "--port": port = left.Dequeue(); break;
                        case "--fresh": erase = true; break;
                        case "--erase-only": eraseOnly = true; break;
                        case "--check": check = true; break;
                        case "--battery": battery = Battery.Parse(left.Dequeue()); break;
                        case "--log": log = left.Dequeue(); break;
                        case "--emulated": flasher.Emulated = true; break;
                        case "--folder": Downloads.Folder = left.Dequeue(); break;
                        default: throw new ArgumentException("Unknown option. See Program.cs.");
                    }
                if (port == null) throw new ArgumentException("Which port? Add --port COM5, for example. Found: " +
                    string.Join(", ", Board.List(out string missing)) + (missing == null ? "" : ", and no driver for a " + missing));
                flasher.Log = say;
                if (eraseOnly) { flasher.Erase(port); say("erased"); return 0; }
                if (check)
                {
                    var found = new Checker { Emulated = flasher.Emulated, Log = say }.Check(port, null);
                    say(found.Text);
                    return found.Good ? 0 : 1;
                }
                var firmware = Firmware.Newest(null);
                say("firmware " + firmware.Version + ", built " + firmware.Built + (firmware.Offline ? ", from an earlier download" : ""));
                flasher.Install(firmware, port, !erase, battery);
                say("installed");
                return 0;
            }
            catch (Exception e) { say("failed: " + e); return 1; }
        }
    }
}
