using System;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Net;
using System.Security.Cryptography;

namespace HeartbeatFlasher
{
    /// <summary>Getting things from the internet, and where they're kept between runs.</summary>
    static class Downloads
    {
        public static string Folder = Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Heartbeat Flasher");

        public static byte[] Get(string url, string accept = null, Action<int> percent = null, long from = 0, long length = 0)
        {
            ServicePointManager.SecurityProtocol |= SecurityProtocolType.Tls12;
            var request = (HttpWebRequest)WebRequest.Create(url);
            request.UserAgent = "Heartbeat-Flasher";     // GitHub refuses requests without one
            request.Accept = accept;
            request.Timeout = request.ReadWriteTimeout = 20000;
            if (request.Proxy != null) request.Proxy.Credentials = CredentialCache.DefaultCredentials;
            if (length > 0) request.AddRange(from, from + length - 1);
            using (var response = (HttpWebResponse)request.GetResponse())
            using (var stream = response.GetResponseStream())
            {
                bool whole = length > 0 && response.StatusCode != HttpStatusCode.PartialContent;   // sent all of it
                long skip = whole ? from : 0;
                long total = length > 0 ? length : response.ContentLength;
                var data = new MemoryStream();
                var buffer = new byte[65536];
                int n;
                while ((n = stream.Read(buffer, 0, buffer.Length)) > 0)
                {
                    int start = (int)Math.Min(skip, n);
                    skip -= start;
                    int count = n - start;
                    if (length > 0) count = (int)Math.Min(count, length - data.Length);
                    data.Write(buffer, start, count);
                    if (total > 0) percent?.Invoke((int)(data.Length * 100 / total));
                    if (length > 0 && data.Length == length) break;
                }
                if (total > 0 && data.Length != total) throw new WebException("The download was cut off.");
                return data.ToArray();
            }
        }

        /// <summary>Written under another name first, so a half-written file is never used.</summary>
        public static void Save(string file, byte[] data)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(file));
            string part = file + "." + Guid.NewGuid().ToString("N") + ".part";
            File.WriteAllBytes(part, data);
            if (File.Exists(file)) File.Delete(file);
            File.Move(part, file);
        }

        public static string Hex(byte[] hash) => string.Concat(hash.Select(b => b.ToString("x2")));
        public static string Sha256(byte[] data) { using (var h = SHA256.Create()) return Hex(h.ComputeHash(data)); }
    }

    /// <summary>
    /// Espressif's own flashing program. Only esptool.exe (14 MB) is fetched out of their 65 MB zip,
    /// and it's only used if it's exactly the file expected here.
    /// </summary>
    static class Esptool
    {
        public const string Version = "5.7.0";
        const string Url = "https://github.com/espressif/esptool/releases/download/v5.7.0/esptool-v5.7.0-windows-amd64.zip";
        const long Offset = 31995596, Length = 14253868;     // where esptool.exe's compressed data is in the zip
        const string Sha256 = "a98579b64ff42147e43dabfdcdc17fe9ae697d78af0eed129cf8bc016ac31916";

        public static string Find(Action<int> percent)
        {
            string file = Path.Combine(Downloads.Folder, "esptool-" + Version + ".exe");
            if (File.Exists(file) && Downloads.Sha256(File.ReadAllBytes(file)) == Sha256) return file;
            byte[] packed;
            try { packed = Downloads.Get(Url, null, percent, Offset, Length); }
            catch (WebException e) { throw new Problem("Couldn't download Espressif's flashing tool. Check the internet connection and try again.", e); }
            var exe = new MemoryStream();
            try { using (var z = new DeflateStream(new MemoryStream(packed), CompressionMode.Decompress)) z.CopyTo(exe); }
            catch (InvalidDataException) { }                 // the check below says so
            if (Downloads.Sha256(exe.ToArray()) != Sha256)
                throw new Problem("The flashing tool that was downloaded isn't the expected file, so it wasn't used. Try again.");
            Downloads.Save(file, exe.ToArray());
            return file;
        }
    }

    /// <summary>Something to tell the person, in words that help.</summary>
    class Problem : Exception
    {
        public Problem(string message, Exception why = null) : base(message, why) { }
    }
}
