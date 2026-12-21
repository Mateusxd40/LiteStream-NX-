// LiteStream NX: builds an installable forwarder NSP (opens sdmc:/switch/LiteStream-NX/LiteStream-NX.nro).
// Port of Moonlight-Switch app/src/forwarder_maker.cpp to the PC. The header key is read from a local
// prod.keys and never printed or written anywhere else.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;

static class NspMaker {
    const int IVFC_BLOCK = 0x4000, EXEFS_BLOCK = 0x10000, META_BLOCK = 0x1000;

    class Entry { public string Name; public byte[] Data; public Entry(string n, byte[] d) { Name = n; Data = d; } }

    static int Main(string[] a) {
        if (a.Length < 7) {
            Console.WriteLine("uso: NspMaker <prod.keys> <exefs_main> <main.npdm> <control.nacp> <icon.jpg> <nro_path> <saida.nsp> [titleid_hex] [nome]");
            return 2;
        }
        byte[] headerKey = ReadHeaderKey(a[0]);
        ulong tid = a.Length > 7 ? Convert.ToUInt64(a[7], 16) : 0x05004C534E580000UL;
        string name = a.Length > 8 ? a[8] : "LiteStream NX";
        string nro = a[5];

        var npdm = File.ReadAllBytes(a[2]);
        PatchNpdm(npdm, tid);
        var nacp = File.ReadAllBytes(a[3]);
        if (nacp.Length != 0x4000) throw new Exception("control.nacp com tamanho errado");
        PatchNacp(nacp, tid, name);

        var exefs = new List<Entry> { new Entry("main", File.ReadAllBytes(a[1])), new Entry("main.npdm", npdm) };
        bool full = nro.StartsWith("romfs=");
        var romfs = full ? null : new List<Entry> {
            new Entry("/nextArgv", Encoding.UTF8.GetBytes(nro)),
            new Entry("/nextNroPath", Encoding.UTF8.GetBytes(nro)),
        };
        var control = new List<Entry> { new Entry("/control.nacp", nacp), new Entry("/icon_AmericanEnglish.dat", File.ReadAllBytes(a[4])) };

        var program = new Nca(); program.Pfs0Section(0, exefs, EXEFS_BLOCK); if (full) program.RomfsRaw(1, File.ReadAllBytes(nro.Substring(6))); else program.RomfsSection(1, romfs);
        byte[] programNca = program.Finish(tid, headerKey, 0);
        var ctrl = new Nca(); ctrl.RomfsSection(0, control);
        byte[] controlNca = ctrl.Finish(tid, headerKey, 2);

        byte[] cnmt = BuildCnmt(tid, new[] { Tuple.Create(programNca, (byte)1), Tuple.Create(controlNca, (byte)3) });
        var meta = new Nca(); meta.Pfs0Section(0, new List<Entry> { new Entry(string.Format("Application_{0:x16}.cnmt", tid), cnmt) }, META_BLOCK);
        byte[] metaNca = meta.Finish(tid, headerKey, 1);

        var nsp = new List<Entry> {
            new Entry(Cid(programNca) + ".nca", programNca),
            new Entry(Cid(controlNca) + ".nca", controlNca),
            new Entry(Cid(metaNca) + ".cnmt.nca", metaNca),
        };
        File.WriteAllBytes(a[6], BuildPfs0(nsp));
        Console.WriteLine("NSP: " + a[6] + "  titleid " + tid.ToString("X16") + "  " + new FileInfo(a[6]).Length + " bytes");
        foreach (var e in nsp) Console.WriteLine("  " + e.Name + "  " + e.Data.Length);
        return 0;
    }

    static byte[] ReadHeaderKey(string path) {
        foreach (var raw in File.ReadAllLines(path)) {
            var l = raw.Trim();
            int eq = l.IndexOf('=');
            if (eq < 0 || l.Substring(0, eq).Trim() != "header_key") continue;
            var hex = l.Substring(eq + 1).Trim();
            if (hex.Length != 64) throw new Exception("header_key com tamanho inesperado");
            return Enumerable.Range(0, 32).Select(i => Convert.ToByte(hex.Substring(i * 2, 2), 16)).ToArray();
        }
        throw new Exception("header_key não encontrado no prod.keys");
    }

    static byte[] Sha(byte[] d, int off, int len) { using (var s = SHA256.Create()) return s.ComputeHash(d, off, len); }
    static byte[] Sha(byte[] d) { return Sha(d, 0, d.Length); }
    static string Cid(byte[] nca) { return string.Concat(Sha(nca).Take(16).Select(b => b.ToString("x2"))); }

    static void W16(byte[] b, int o, ushort v) { BitConverter.GetBytes(v).CopyTo(b, o); }
    static void W32(byte[] b, int o, uint v) { BitConverter.GetBytes(v).CopyTo(b, o); }
    static void W64(byte[] b, int o, ulong v) { BitConverter.GetBytes(v).CopyTo(b, o); }
    static uint R32(byte[] b, int o) { return BitConverter.ToUInt32(b, o); }

    static byte[] Pad(byte[] d, int align) {
        int n = (d.Length + align - 1) / align * align;
        if (n == d.Length) return d;
        var r = new byte[n]; Buffer.BlockCopy(d, 0, r, 0, d.Length); return r;
    }

    // ---------- NPDM / NACP ----------
    static void PatchNpdm(byte[] n, ulong tid) {
        if (Encoding.ASCII.GetString(n, 0, 4) != "META") throw new Exception("main.npdm inválido");
        var title = new byte[0x10]; Encoding.ASCII.GetBytes("Application").CopyTo(title, 0);
        title.CopyTo(n, 0x20);
        Array.Clear(n, 0x30, 0x10);
        int aci0 = (int)R32(n, 0x70), acid = (int)R32(n, 0x78);
        W64(n, aci0 + 0x10, tid);
        W64(n, acid + 0x210, tid);
        W64(n, acid + 0x218, tid);
        // Atmosphère 1.8+ needs the kernel version capability (same patch the app applies on console).
        PatchKernelCaps(n, aci0 + (int)R32(n, aci0 + 0x30), (int)R32(n, aci0 + 0x34));
        PatchKernelCaps(n, acid + (int)R32(n, acid + 0x230), (int)R32(n, acid + 0x234));
    }
    static void PatchKernelCaps(byte[] n, int off, int size) {
        const uint pattern = (1u << 16) - 1, mask = (1u << 16) | pattern;
        for (int i = 0; i < size; i += 4) {
            uint cap = R32(n, off + i);
            if ((cap & mask) == pattern) { W32(n, off + i, (1u << 19) | pattern); return; }
        }
    }
    static void PatchNacp(byte[] n, ulong tid, string name) {
        for (int l = 0; l < 16; l++) {
            Array.Clear(n, l * 0x300, 0x200);
            var nb = Encoding.UTF8.GetBytes(name); Buffer.BlockCopy(nb, 0, n, l * 0x300, Math.Min(nb.Length, 0x1FF));
        }
        n[0x3025] = 0; n[0x3026] = 0; n[0x3027] = 1;      // startup account, switch lock, add-on registration
        if (R32(n, 0x302C) == 0) W32(n, 0x302C, 1);        // supported languages
        n[0x3034] = 0; n[0x3035] = 1;  // video capture "Enabled": the app calls appletInitializeGamePlayRecording n[0x3036] = 0; n[0x3037] = 0;
        W64(n, 0x3038, tid);                                // presence group
        W64(n, 0x3070, tid ^ 0x1000);                       // add-on base
        W64(n, 0x3078, tid);                                // save owner
        for (int o = 0x3080; o < 0x30A0; o += 8) W64(n, o, 0); // save sizes
        Encoding.ASCII.GetBytes("moonlite").CopyTo(n, 0x30A8);
        for (int i = 0; i < 8; i++) W64(n, 0x30B0 + i * 8, tid);
        n[0x30F0] = 2; n[0x30F1] = 0;                       // logo type / handling
        W64(n, 0x30F8, tid);                                // pseudo device id seed
        for (int o = 0x3148; o < 0x3168; o += 8) W64(n, o, 0); // max save sizes
    }

    // ---------- CNMT ----------
    static byte[] BuildCnmt(ulong tid, Tuple<byte[], byte>[] ncas) {
        var b = new byte[0x20 + 0x10 + 0x38 * ncas.Length + 0x20];
        W64(b, 0, tid); W32(b, 8, 0); b[0xC] = 0x80;
        W16(b, 0xE, 0x10); W16(b, 0x10, (ushort)ncas.Length); W16(b, 0x12, 0);
        W64(b, 0x20, tid | 0x800);
        for (int i = 0; i < ncas.Length; i++) {
            int o = 0x30 + i * 0x38; var h = Sha(ncas[i].Item1);
            Buffer.BlockCopy(h, 0, b, o, 0x20);
            Buffer.BlockCopy(h, 0, b, o + 0x20, 0x10);
            ulong sz = (ulong)ncas[i].Item1.Length;
            for (int k = 0; k < 6; k++) b[o + 0x30 + k] = (byte)(sz >> (8 * k));
            b[o + 0x36] = ncas[i].Item2; b[o + 0x37] = 0;
        }
        return b;
    }

    // ---------- PFS0 ----------
    static byte[] BuildPfs0(List<Entry> files) {
        var strings = new List<byte>(); var offs = new List<int>();
        foreach (var f in files) { offs.Add(strings.Count); strings.AddRange(Encoding.ASCII.GetBytes(f.Name)); strings.Add(0); }
        while (strings.Count % 0x20 != 0) strings.Add(0);
        using (var ms = new MemoryStream()) {
            var h = new byte[0x10]; Encoding.ASCII.GetBytes("PFS0").CopyTo(h, 0); W32(h, 4, (uint)files.Count); W32(h, 8, (uint)strings.Count);
            ms.Write(h, 0, h.Length);
            ulong data = 0;
            for (int i = 0; i < files.Count; i++) {
                var e = new byte[0x18]; W64(e, 0, data); W64(e, 8, (ulong)files[i].Data.Length); W32(e, 0x10, (uint)offs[i]);
                ms.Write(e, 0, e.Length); data += (ulong)files[i].Data.Length;
            }
            ms.Write(strings.ToArray(), 0, strings.Count);
            foreach (var f in files) ms.Write(f.Data, 0, f.Data.Length);
            return ms.ToArray();
        }
    }

    // ---------- RomFS (same layout as the app) ----------
    static uint PathHash(uint parent, byte[] p) { uint h = parent ^ 123456789; foreach (var c in p) { h = (h >> 5) | (h << 27); h ^= c; } return h; }
    static uint HashCount(uint n) {
        if (n < 3) return 3; if (n < 19) return n | 1;
        uint c = n; while (c % 2 == 0 || c % 3 == 0 || c % 5 == 0 || c % 7 == 0 || c % 11 == 0 || c % 13 == 0 || c % 17 == 0) c++; return c;
    }
    static byte[] BuildRomfs(List<Entry> files, out long rawSize) {
        // files are all in the root directory; entry names start with '/'.
        // The app inserts each new file right after the first one in both lists.
        var order = new List<int>();
        for (int i = 0; i < files.Count; i++) { if (order.Count == 0) order.Add(i); else order.Insert(1, i); }
        var names = files.Select(f => Encoding.UTF8.GetBytes(f.Name.Substring(1))).ToArray();
        var entOff = new uint[files.Count]; var dataOff = new long[files.Count];
        // entry/data offsets are assigned in "next" list order
        uint eo = 0; long part = 0;
        foreach (int i in order) {
            part = (part + 0xF) & ~0xFL; dataOff[i] = part; entOff[i] = eo;
            part += files[i].Data.Length; eo += (uint)(0x20 + ((names[i].Length + 3) & ~3));
        }
        uint fileTableSize = eo, dirTableSize = 0x18;
        uint dirCount = HashCount(1), fileCount = HashCount((uint)files.Count);
        var dirHash = Enumerable.Repeat(0xFFFFFFFFu, (int)dirCount).ToArray();
        var fileHash = Enumerable.Repeat(0xFFFFFFFFu, (int)fileCount).ToArray();
        var fileTable = new byte[fileTableSize];
        // sibling list (same insertion rule as "next")
        var sib = order;
        foreach (int i in order) {
            int o = (int)entOff[i];
            int pos = sib.IndexOf(i);
            W32(fileTable, o, 0);
            W32(fileTable, o + 4, pos + 1 < sib.Count ? entOff[sib[pos + 1]] : 0xFFFFFFFF);
            W64(fileTable, o + 8, (ulong)dataOff[i]); W64(fileTable, o + 0x10, (ulong)files[i].Data.Length);
            uint h = PathHash(0, names[i]) % fileCount;
            W32(fileTable, o + 0x18, fileHash[h]); fileHash[h] = entOff[i];
            W32(fileTable, o + 0x1C, (uint)names[i].Length);
            Buffer.BlockCopy(names[i], 0, fileTable, o + 0x20, names[i].Length);
        }
        var dirTable = new byte[dirTableSize];
        W32(dirTable, 0, 0); W32(dirTable, 4, 0xFFFFFFFF); W32(dirTable, 8, 0xFFFFFFFF);
        W32(dirTable, 0xC, files.Count > 0 ? entOff[order[0]] : 0xFFFFFFFF);
        uint dh = PathHash(0, new byte[0]) % dirCount; W32(dirTable, 0x10, dirHash[dh]); dirHash[dh] = 0; W32(dirTable, 0x14, 0);

        long dirHashOff = (part + 0x200 + 3) & ~3L;
        long dirTableOff = dirHashOff + dirCount * 4, fileHashOff = dirTableOff + dirTableSize, fileTableOff = fileHashOff + fileCount * 4;
        long total = fileTableOff + fileTableSize;
        var r = new byte[total];
        long[] hdr = { 0x50, dirHashOff, dirCount * 4, dirTableOff, dirTableSize, fileHashOff, fileCount * 4, fileTableOff, fileTableSize, 0x200 };
        for (int i = 0; i < hdr.Length; i++) W64(r, i * 8, (ulong)hdr[i]);
        for (int i = 0; i < files.Count; i++) Buffer.BlockCopy(files[i].Data, 0, r, (int)(0x200 + dataOff[i]), files[i].Data.Length);
        for (int i = 0; i < dirCount; i++) W32(r, (int)dirHashOff + i * 4, dirHash[i]);
        Buffer.BlockCopy(dirTable, 0, r, (int)dirTableOff, dirTable.Length);
        for (int i = 0; i < fileCount; i++) W32(r, (int)fileHashOff + i * 4, fileHash[i]);
        Buffer.BlockCopy(fileTable, 0, r, (int)fileTableOff, fileTable.Length);
        rawSize = total;
        return Pad(r, IVFC_BLOCK);
    }

    static byte[] IvfcLevel(byte[] src) {
        using (var ms = new MemoryStream()) {
            for (int i = 0; i < src.Length; i += IVFC_BLOCK) { int n = Math.Min(IVFC_BLOCK, src.Length - i); var h = Sha(src, i, n); ms.Write(h, 0, h.Length); }
            return Pad(ms.ToArray(), IVFC_BLOCK);
        }
    }

    // ---------- NCA ----------
    class Nca {
        public byte[] Header = new byte[0xC00];
        MemoryStream body = new MemoryStream();
        long Pos { get { return 0xC00 + body.Length; } }
        void Write(byte[] d) { body.Write(d, 0, d.Length); }
        void PadTo(int align) { long p = Pos; long n = (align - p % align) % align; if (n > 0) Write(new byte[n]); }
        void Section(int idx, long start, long end) {
            int o = 0x240 + idx * 0x10; W32(Header, o, (uint)(start / 0x200)); W32(Header, o + 4, (uint)(end / 0x200)); Header[o + 8] = 1;
        }
        int Fs(int idx) { return 0x400 + idx * 0x200; }
        void FsHash(int idx) { Buffer.BlockCopy(Sha(Header, Fs(idx), 0x200), 0, Header, 0x280 + idx * 0x20, 0x20); }

        public void Pfs0Section(int idx, List<Entry> files, int block) {
            long start = Pos;
            var pfs = BuildPfs0(files);
            using (var t = new MemoryStream()) {
                for (int i = 0; i < pfs.Length; i += block) { var h = Sha(pfs, i, Math.Min(block, pfs.Length - i)); t.Write(h, 0, h.Length); }
                var table = t.ToArray();
                Write(table);
                long pad = (0x200 - table.Length % 0x200) % 0x200; if (pad > 0) Write(new byte[pad]);
                Write(pfs); PadTo(0x200);
                Section(idx, start, Pos);
                int f = Fs(idx);
                W16(Header, f, 2); Header[f + 2] = 1; Header[f + 3] = 2; Header[f + 4] = 1;
                Buffer.BlockCopy(Sha(table), 0, Header, f + 0x8, 0x20);
                W32(Header, f + 0x28, (uint)block); W32(Header, f + 0x2C, 2);
                W64(Header, f + 0x30, 0); W64(Header, f + 0x38, (ulong)table.Length);
                W64(Header, f + 0x40, (ulong)(table.Length + pad)); W64(Header, f + 0x48, (ulong)pfs.Length);
                FsHash(idx);
            }
        }

        public void RomfsSection(int idx, List<Entry> files) { long raw; var img = BuildRomfs(files, out raw); RomfsLevels(idx, img, raw); }
        public void RomfsRaw(int idx, byte[] image) { RomfsLevels(idx, Pad(image, IVFC_BLOCK), image.Length); }
        void RomfsLevels(int idx, byte[] level5, long raw) {
            long start = Pos;
            var lv = new byte[6][];
            lv[5] = level5;
            for (int l = 4; l >= 0; l--) lv[l] = IvfcLevel(lv[l + 1]);
            int f = Fs(idx);
            W16(Header, f, 2); Header[f + 2] = 0; Header[f + 3] = 3; Header[f + 4] = 1;
            W32(Header, f + 0x8, 0x43465649); W32(Header, f + 0xC, 0x20000); W32(Header, f + 0x10, 0x20); W32(Header, f + 0x14, 7);
            ulong logical = 0;
            for (int l = 0; l < 6; l++) {
                int o = f + 0x18 + l * 0x18;
                ulong size = l == 5 ? (ulong)raw : (ulong)lv[l].Length;
                W64(Header, o, logical); W64(Header, o + 8, size); W32(Header, o + 0x10, 0x0E);
                logical += size;
            }
            foreach (var d in lv) Write(d);
            PadTo(0x200);
            Buffer.BlockCopy(Sha(lv[0]), 0, Header, f + 0xC8, 0x20);
            Section(idx, start, Pos);
            FsHash(idx);
        }

        public byte[] Finish(ulong tid, byte[] key, byte contentType) {
            Encoding.ASCII.GetBytes("NCA3").CopyTo(Header, 0x200);
            Header[0x204] = 0; Header[0x205] = contentType;
            W64(Header, 0x208, (ulong)Pos); W64(Header, 0x210, tid); W32(Header, 0x21C, 0x000C1100);
            var enc = XtsEncrypt(Header, key);
            var r = new byte[Pos];
            Buffer.BlockCopy(enc, 0, r, 0, 0xC00);
            var b = body.ToArray(); Buffer.BlockCopy(b, 0, r, 0xC00, b.Length);
            return r;
        }
    }

    // AES-128-XTS with Nintendo's big-endian sector tweak, 0x200 sectors starting at 0.
    static byte[] XtsEncrypt(byte[] data, byte[] key) {
        var k1 = key.Take(16).ToArray(); var k2 = key.Skip(16).Take(16).ToArray();
        var outp = new byte[data.Length];
        using (var aes = Aes.Create()) {
            aes.Mode = CipherMode.ECB; aes.Padding = PaddingMode.None;
            using (var e1 = aes.CreateEncryptor(k1, null)) using (var e2 = aes.CreateEncryptor(k2, null)) {
                for (int s = 0; s * 0x200 < data.Length; s++) {
                    var tw = new byte[16]; ulong sec = (ulong)s;
                    for (int i = 0; i < 8; i++) tw[15 - i] = (byte)(sec >> (8 * i));
                    var t = new byte[16]; e2.TransformBlock(tw, 0, 16, t, 0);
                    for (int bOff = 0; bOff < 0x200; bOff += 16) {
                        int o = s * 0x200 + bOff; var blk = new byte[16];
                        for (int i = 0; i < 16; i++) blk[i] = (byte)(data[o + i] ^ t[i]);
                        var c = new byte[16]; e1.TransformBlock(blk, 0, 16, c, 0);
                        for (int i = 0; i < 16; i++) outp[o + i] = (byte)(c[i] ^ t[i]);
                        int carry = 0;
                        for (int i = 0; i < 16; i++) { int nc = t[i] >> 7; t[i] = (byte)((t[i] << 1) | carry); carry = nc; }
                        if (carry != 0) t[0] ^= 0x87;
                    }
                }
            }
        }
        return outp;
    }
}
