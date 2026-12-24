using System;
using System.Collections.Generic;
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

        /// <summary>What's plugged in, likely ones first. missingDriver: the USB chip that Windows has no driver for, or null.</summary>
        public static List<Board> List(out string missingDriver)
        {
            missingDriver = null;
            var found = new List<Board>();
            using (var search = new ManagementObjectSearcher("SELECT Name, PNPDeviceID, ConfigManagerErrorCode FROM Win32_PnPEntity WHERE PNPDeviceID LIKE 'USB%' OR PNPDeviceID LIKE 'FTDIBUS%'"))
            using (var devices = search.Get())
                foreach (ManagementBaseObject d in devices)
                {
                    string id = (d["PNPDeviceID"] as string ?? "").ToUpperInvariant(), name = d["Name"] as string ?? "";
                    string chip = Chip(id);
                    var port = Regex.Match(name, @"\((COM\d+)\)");
                    if (port.Success) found.Add(new Board { Port = port.Groups[1].Value, Name = port.Groups[1].Value + "  -  " + (chip ?? name.Replace(port.Value, "").Trim()), Likely = chip != null });
                    else if (chip != null && Convert.ToInt32(d["ConfigManagerErrorCode"] ?? 0) != 0) missingDriver = chip;
                }
            return found.OrderByDescending(b => b.Likely).ThenBy(b => b.Port.Length).ThenBy(b => b.Port).ToList();
        }

        public static string Chip(string id) => id.Contains("VID_1A86") ? "CH340 USB chip" : id.Contains("VID_10C4") ? "CP210x USB chip" : null;

        public static string DriverPage(string chip) => chip.StartsWith("CH340")
            ? "https://www.wch-ic.com/downloads/CH341SER_EXE.html"
            : "https://www.silabs.com/developer-tools/usb-to-uart-bridge-vcp-drivers";
    }
}
