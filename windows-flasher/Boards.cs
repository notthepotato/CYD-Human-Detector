using System;
using System.Collections.Generic;
using System.IO.Ports;
using System.Linq;
using System.Management;
using System.Text.RegularExpressions;

namespace HeartbeatFlasher
{
    /// <summary>A USB serial port that could be the detector.</summary>
    class Board
    {
        public string Port, Name;
        public bool Likely;           // has one of the USB chips these boards come with
        public override string ToString() => Name;

        public bool BuiltIn;         // its chip does USB itself, like an ESP32-S3: an original ESP32 can't

        /// <summary>What's plugged in, likely ones first. missingDriver: the USB chip that Windows has no driver for, or null.</summary>
        public static List<Board> List(out string missingDriver)
        {
            var devices = new List<string[]>();
            using (var search = new ManagementObjectSearcher("SELECT Name, PNPDeviceID, ConfigManagerErrorCode FROM Win32_PnPEntity WHERE Name LIKE '%(COM%' OR PNPDeviceID LIKE 'USB%' OR PNPDeviceID LIKE 'FTDIBUS%'"))
            using (var found = search.Get())
                foreach (ManagementBaseObject d in found)
                    devices.Add(new[] { d["PNPDeviceID"] as string ?? "", d["Name"] as string ?? "", Convert.ToString(d["ConfigManagerErrorCode"] ?? 0) });
            return Sort(devices, SerialPort.GetPortNames(), out missingDriver);
        }

        /// <summary>Makes the list from what Windows says. devices: id, name and error code of each. ports: every serial port there is.</summary>
        public static List<Board> Sort(IEnumerable<string[]> devices, IEnumerable<string> ports, out string missingDriver)
        {
            missingDriver = null;
            var found = new List<Board>();
            var others = new HashSet<string>();
            foreach (var d in devices)
            {
                string id = d[0].ToUpperInvariant(), name = d[1], chip = Chip(id);
                bool builtIn = id.Contains("VID_303A");
                var port = Regex.Match(name, @"\((COM\d+)\)");
                if (!port.Success) { if (chip != null && d[2] != "0") missingDriver = chip; continue; }
                string com = port.Groups[1].Value;
                if (!id.StartsWith("USB") && !id.StartsWith("FTDIBUS")) { others.Add(com); continue; }    // Bluetooth, or built into the PC
                found.Add(new Board { Port = com, Name = com + "  -  " + (chip ?? (builtIn ? "Espressif chip with its own USB" : name.Replace(port.Value, "").Trim())), Likely = chip != null, BuiltIn = builtIn });
            }
            // One that Windows only just added, as when a board goes into bootloader mode, can be missing above
            foreach (string com in ports.Distinct().Where(p => !others.Contains(p) && found.All(b => b.Port != p)))
                found.Add(new Board { Port = com, Name = com + "  -  Serial port" });
            return found.OrderByDescending(b => b.Likely).ThenBy(b => b.Port.Length).ThenBy(b => b.Port).ToList();
        }

        public static string Chip(string id) => id.Contains("VID_1A86") ? "CH340 USB chip" : id.Contains("VID_10C4") ? "CP210x USB chip" : null;

        public static string DriverPage(string chip) => chip.StartsWith("CH340")
            ? "https://www.wch-ic.com/downloads/CH341SER_EXE.html"
            : "https://www.silabs.com/developer-tools/usb-to-uart-bridge-vcp-drivers";
    }
}
