using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Security.Cryptography;
using System.Text;
using System.Web.Script.Serialization;

namespace HeartbeatFlasher
{
    /// <summary>The newest cyd-human-detector-full.bin from the repo's prebuilt folder, checked.</summary>
    class Firmware
    {
        const string Repo = "notthepotato/CYD-Human-Detector", Name = "cyd-human-detector-full.bin";
        const string FolderUrl = "https://api.github.com/repos/" + Repo + "/contents/prebuilt?ref=master";
        const string RawUrl = "https://raw.githubusercontent.com/" + Repo + "/master/prebuilt/" + Name;

        const int AppStart = 0x10000, TagStart = AppStart + 0x120;     // see include/firmware_image.h

        public readonly byte[] Data;
        public readonly string Version, Built;
        public bool Offline;          // GitHub couldn't be reached: this is the last one downloaded

        /// <summary>One piece of the file, and where in the flash it goes.</summary>
        public struct Piece { public int Address, Length; }

        public Firmware(byte[] data)
        {
            Data = data;
            if (data.Length < AppStart + 0x200 || Text(TagStart, 16) != "CYDHD-FIRMWARE" || data[AppStart] != 0xE9 || data[0x1000] != 0xE9)
                throw new Problem("The downloaded file isn't Human Detector firmware.");
            if (Text(TagStart + 32, 16) != "ESP32-2432S028R") throw new Problem("The downloaded firmware is for a different board.");
            // The app ends with the SHA-256 of everything in it, so a damaged download shows
            using (var h = SHA256.Create())
                if (!h.ComputeHash(data, AppStart, data.Length - AppStart - 32).SequenceEqual(data.Skip(data.Length - 32)))
                    throw new Problem("The firmware download is damaged. Try again.");
            Version = Text(TagStart + 16, 16);
            Built = Text(TagStart + 48, 24);
        }

        string Text(int at, int size) => Encoding.ASCII.GetString(Data, at, size).Split('\0')[0];

        /// <summary>
        /// What to write. The board keeps its settings (zones, Wi-Fi, calibration) in the "nvs" part of the
        /// flash, so keeping them means leaving that part alone.
        /// </summary>
        public List<Piece> Pieces(bool keepSettings)
        {
            if (!keepSettings) return new List<Piece> { new Piece { Address = 0, Length = Data.Length } };
            var nvs = Partition("nvs");
            int start = nvs.Address, end = nvs.Address + nvs.Length;
            if (start > 0x8000 && end <= AppStart)
                return new List<Piece> { new Piece { Address = 0, Length = start }, new Piece { Address = end, Length = Data.Length - end } };
            throw new Problem("This firmware's layout isn't the expected one, so the settings can't be kept. Tick \"Erase everything\" to install it anyway.");
        }

        /// <summary>From the partition table; Length 0 if it isn't there.</summary>
        Piece Partition(string name)
        {
            for (int at = 0x8000; Data[at] == 0xAA && Data[at + 1] == 0x50; at += 32)
                if (Text(at + 12, 16) == name)
                    return new Piece { Address = BitConverter.ToInt32(Data, at + 4), Length = BitConverter.ToInt32(Data, at + 8) };
            return new Piece();
        }

        /// <summary>Where the battery's settings go for the first start.</summary>
        public int NoteAddress()
        {
            var p = Partition("spiffs");
            if (System.Version.Parse(Version) < new System.Version(2, 11) || p.Length < 4096 || p.Address < Data.Length)
                throw new Problem("Firmware " + Version + " can't be given a battery from here. Choose \"" + Battery.Leave.Name + "\", and set it on the sensor: Settings, Battery.");
            return p.Address;
        }

        public static Firmware Newest(Action<int> percent)
        {
            try
            {
                string sha;
                try { sha = NewestSha(); }
                catch (WebException) { sha = null; }         // GitHub allows 60 of these an hour; the file itself has no such limit
                if (sha == null) return Keep(Downloads.Get(RawUrl, null, percent));

                foreach (string file in Kept())
                    try { var data = File.ReadAllBytes(file); if (GitSha(data) == sha) { File.SetLastWriteTimeUtc(file, DateTime.UtcNow); return new Firmware(data); } }
                    catch (Exception e) when (e is IOException || e is Problem || e is UnauthorizedAccessException) { }
                // Asked for by its hash, so it's this exact file even in the minutes after a new one is pushed
                var fresh = Downloads.Get("https://api.github.com/repos/" + Repo + "/git/blobs/" + sha, "application/vnd.github.raw", percent);
                if (GitSha(fresh) != sha) throw new Problem("The firmware download is damaged. Try again.");
                return Keep(fresh);
            }
            catch (Exception e) when (e is WebException || e is IOException)
            {
                foreach (string file in Kept())
                    try { return new Firmware(File.ReadAllBytes(file)) { Offline = true }; }
                    catch (Exception x) when (x is IOException || x is Problem) { }
                throw new Problem("Couldn't download the firmware from GitHub. Check the internet connection and try again.", e);
            }
        }

        static string NewestSha()
        {
            var json = Encoding.UTF8.GetString(Downloads.Get(FolderUrl, "application/vnd.github+json"));
            var files = new JavaScriptSerializer().Deserialize<List<Dictionary<string, object>>>(json);
            var full = files.FirstOrDefault(f => (string)f["name"] == Name) ?? throw new Problem("The prebuilt folder on GitHub has no " + Name + ".");
            return (string)full["sha"];
        }

        static string GitSha(byte[] data)
        {
            var head = Encoding.ASCII.GetBytes("blob " + data.Length + "\0");
            using (var h = SHA1.Create()) return Downloads.Hex(h.ComputeHash(head.Concat(data).ToArray()));
        }

        static Firmware Keep(byte[] data)
        {
            var firmware = new Firmware(data);
            Downloads.Save(Path.Combine(Downloads.Folder, "firmware-" + GitSha(data).Substring(0, 12) + ".bin"), data);
            return firmware;
        }

        /// <summary>The ones downloaded before, last used first.</summary>
        static IEnumerable<string> Kept() => Directory.Exists(Downloads.Folder)
            ? Directory.GetFiles(Downloads.Folder, "firmware-*.bin").OrderByDescending(File.GetLastWriteTimeUtc) : Enumerable.Empty<string>();
    }
}
