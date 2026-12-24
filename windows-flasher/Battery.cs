using System;
using System.Globalization;
using System.Linq;
using System.Text;

namespace HeartbeatFlasher
{
    /// <summary>
    /// The battery the sensor is set up for. It goes into a corner of the flash the firmware doesn't
    /// otherwise use, and the sensor takes it from there on its first start (readSetupNote() in
    /// include/settings.h).
    /// </summary>
    class Battery
    {
        // What the ESP32's IO35 pin may get from a full battery: the same limit as the firmware's
        const double PinMax = 2.9;

        public string Name;
        public string Wiring = "";      // what to know before connecting it
        public string Problem;          // why it can't be used, or null
        string settings;                // config.txt lines, or null to leave the sensor's own alone

        public override string ToString() => Name;
        public bool Changes => settings != null;
        public bool IsCustom;

        public static readonly Battery Leave = new Battery { Name = "Leave it as it is on the sensor", Wiring = "A new sensor starts with the battery gauge off." };
        public static readonly Battery None = new Battery { Name = "No battery: a 5 V supply", settings = "battery = off\n", Wiring = "Turns the battery gauge off." };
        public static readonly Battery Pack = new Battery
        {
            Name = "12 V or 24 V LiPo pack (airsoft)", settings = "battery = on\nbattery_type = lipo\nbattery_divider = 11\nbattery_cells = auto\n",
            Wiring = "Needs 10k from battery + to IO35, and 1k from IO35 to GND.",
        };
        public static readonly Battery Cell = new Battery
        {
            Name = "One rechargeable 3.7 V cell", settings = "battery = on\nbattery_type = cell\nbattery_divider = 2\n",
            Wiring = "Needs 10k from battery + to IO35, and 10k from IO35 to GND. Never connect a bigger battery to these: it destroys the board.",
        };

        public static Battery Custom(string full, string empty, string r1, string r2)
        {
            var b = new Battery { Name = "Custom...", IsCustom = true };
            double f = Number(full), e = Number(empty), a = Number(r1), c = Number(r2);
            if (new[] { f, e, a, c }.Any(double.IsNaN)) b.Problem = "Fill in all four with numbers.";
            else if (f < 0.5 || f > 60 || e < 0.5) b.Problem = "The voltages have to be from 0.5 to 60 V.";
            else if (e >= f) b.Problem = "The full voltage has to be higher than the empty one.";
            else if (c <= 0 || a < 0) b.Problem = "The resistors have to be more than 0.";
            if (b.Problem != null) return b;

            double ratio = Math.Round((a + c) / c, 2), pin = f * c / (a + c);
            if (pin > PinMax)
                b.Problem = "Don't connect this: IO35 would get " + Text(pin, "0.0") + " V from a full battery, and more than " + Text(PinMax, "0.0") +
                    " V can destroy it. With R2 = " + Text(c, "0.##") + "k, R1 has to be " + Text(Math.Ceiling((f / PinMax - 1) * c * 10) / 10, "0.#") + "k or more.";
            else if (ratio > 20) b.Problem = "R1 is too big for R2: the sensor can use a ratio of up to 20, and this is " + Text(ratio, "0.#") + ".";
            if (b.Problem != null) return b;
            b.Wiring = "IO35 gets " + Text(pin, "0.0#") + " V from a full battery: safe." + (pin < 0.8 ? " It's low, though, so the reading will be rough." : "");
            b.settings = "battery = on\nbattery_type = custom\nbattery_divider = " + Text(ratio, "0.##") + "\nbattery_full = " + Text(f, "0.##") + "\nbattery_empty = " + Text(e, "0.##") + "\n";
            return b;
        }

        /// <summary>For the command line: leave, none, pack, cell or custom:FULL,EMPTY,R1,R2.</summary>
        public static Battery Parse(string text)
        {
            foreach (var pair in new[] { Tuple.Create("leave", Leave), Tuple.Create("none", None), Tuple.Create("pack", Pack), Tuple.Create("cell", Cell) })
                if (text == pair.Item1) return pair.Item2;
            var parts = text.StartsWith("custom:") ? text.Substring(7).Split(',') : new string[0];
            if (parts.Length != 4) throw new ArgumentException("--battery leave, none, pack, cell or custom:FULL,EMPTY,R1,R2");
            var b = Custom(parts[0], parts[1], parts[2], parts[3]);
            return b.Problem == null ? b : throw new Problem(b.Problem);
        }

        /// <summary>The 4096 bytes for the flash.</summary>
        public byte[] Note()
        {
            var text = Encoding.ASCII.GetBytes(settings);
            uint hash = 2166136261;
            foreach (byte c in text) hash = unchecked((hash ^ c) * 16777619);
            var note = Enumerable.Repeat((byte)0xFF, 4096).ToArray();
            Array.Clear(note, 0, 16);
            Encoding.ASCII.GetBytes("CYDHD-SETUP").CopyTo(note, 0);
            for (int i = 0; i < 4; i++) { note[16 + i] = (byte)(text.Length >> 8 * i); note[20 + i] = (byte)(hash >> 8 * i); }
            text.CopyTo(note, 24);
            return note;
        }

        // Both 3.7 and 3,7 work, whatever the PC's language
        static double Number(string s) =>
            double.TryParse(s.Trim().Replace(',', '.'), NumberStyles.AllowDecimalPoint, CultureInfo.InvariantCulture, out double v) ? v : double.NaN;
        static string Text(double v, string format) => v.ToString(format, CultureInfo.InvariantCulture);
    }
}
