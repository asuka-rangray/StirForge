# StirForge のアイコン (src\resources\StirForge.ico・Doc.ico) を描いて生成する。
#   本体: 16 進ダンプを背景に、赤熱したバイト「FF」を金槌で鍛える絵 (バイナリエディタ + Forge = 鍛冶場)
#   文書: 16 進ダンプの書かれた用紙に、同じ「FF」と金槌の印
# 32x32 の設計座標で描き、各サイズに拡大縮小する。24px 以下は線を太く・要素を減らした小さいサイズ用の絵にする。
# 実行: powershell -ExecutionPolicy Bypass -File tools\MakeIcons.ps1
#   環境変数 ICON_PREVIEW_DIR を指定すると、各サイズの PNG もそこへ書き出す。
param([string]$OutDir = (Join-Path (Split-Path -Parent $PSScriptRoot) 'src\resources'))
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.IO;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Collections.Generic;

public static class IconMaker {
    static GraphicsPath RoundRect(float x, float y, float w, float h, float r) {
        var p = new GraphicsPath(); float d = r * 2;
        p.AddArc(x, y, d, d, 180, 90); p.AddArc(x + w - d, y, d, d, 270, 90);
        p.AddArc(x + w - d, y + h - d, d, d, 0, 90); p.AddArc(x, y + h - d, d, d, 90, 90);
        p.CloseFigure(); return p;
    }
    // 文字列を枠いっぱいに (縦横比を保って) 中央に描く
    static void Str(Graphics g, string s, RectangleF r, Brush b) {
        using (var path = new GraphicsPath()) using (var ff = new FontFamily("Consolas")) {
            path.AddString(s, ff, (int)FontStyle.Bold, 100f, new PointF(0, 0), StringFormat.GenericTypographic);
            RectangleF bb = path.GetBounds();
            float k = Math.Min(r.Width / bb.Width, r.Height / bb.Height);
            using (var m = new Matrix()) {
                m.Translate(r.X + (r.Width - bb.Width * k) / 2, r.Y + (r.Height - bb.Height * k) / 2);
                m.Scale(k, k); m.Translate(-bb.X, -bb.Y); path.Transform(m);
            }
            g.FillPath(b, path);
        }
    }
    static void Shadow(Graphics g, GraphicsPath p, float dx, float dy, int a) {
        using (var s = (GraphicsPath)p.Clone()) using (var m = new Matrix()) {
            m.Translate(dx, dy); s.Transform(m);
            using (var b = new SolidBrush(Color.FromArgb(a, 0, 0, 0))) g.FillPath(b, s);
        }
    }
    static void HexBackdrop(Graphics g, float x, float y, float w, float h, int alpha, Color c) {
        string[] t = { "4D 5A 90 00", "03 00 00 00", "04 00 FF FF", "B8 00 00 00", "00 40 00 00" };
        float lh = h / t.Length;
        using (var b = new SolidBrush(Color.FromArgb(alpha, c)))
            for (int i = 0; i < t.Length; i++) Str(g, t[i], new RectangleF(x, y + i * lh + lh * 0.2f, w, lh * 0.58f), b);
    }
    // 赤熱したバイト「FF」のブロック
    static void HotByte(Graphics g, RectangleF r, float radius, bool small) {
        using (var blk = RoundRect(r.X, r.Y, r.Width, r.Height, radius)) {
            Shadow(g, blk, small ? 0.8f : 0.6f, small ? 0.9f : 0.8f, 120);
            using (var br = new LinearGradientBrush(new RectangleF(r.X, r.Y - 0.1f, r.Width, r.Height + 0.2f), Color.FromArgb(255, 232, 120), Color.FromArgb(235, 80, 20), 90f)) g.FillPath(br, blk);
            using (var pen = new Pen(Color.FromArgb(130, 30, 0), small ? 0.9f : 0.6f)) g.DrawPath(pen, blk);
        }
        float px = r.Width * 0.12f, py = r.Height * 0.16f;
        var tr = new RectangleF(r.X + px, r.Y + py, r.Width - px * 2, r.Height - py * 2);
        using (var b = new LinearGradientBrush(new RectangleF(tr.X, tr.Y - 0.1f, tr.Width, tr.Height + 0.2f), Color.FromArgb(120, 20, 0), Color.FromArgb(70, 10, 0), 90f))
            Str(g, "FF", tr, b);
    }
    // 金槌 (cx, cy: 頭の中心、scale: 大きさ、angle: 傾き)
    static void Hammer(Graphics g, float cx, float cy, float scale, float angle, bool small) {
        var st = g.Save();
        g.TranslateTransform(cx, cy); g.RotateTransform(angle); g.ScaleTransform(scale, scale);
        float hw = small ? 1.6f : 1.1f;
        using (var h = RoundRect(-hw, -1, hw * 2, 15, hw * 0.9f)) {
            using (var br = new LinearGradientBrush(new RectangleF(-hw - 0.1f, 0, hw * 2 + 0.2f, 1), Color.FromArgb(214, 150, 86), Color.FromArgb(120, 70, 30), 0f)) g.FillPath(br, h);
            using (var pen = new Pen(Color.FromArgb(70, 40, 10), small ? 0.6f : 0.4f)) g.DrawPath(pen, h);
        }
        float hh = small ? 6f : 5f;
        using (var hd = RoundRect(-5, -hh, 10, hh, 1)) {
            Shadow(g, hd, 0.4f, 0.6f, 90);
            using (var br = new LinearGradientBrush(new RectangleF(-5, -hh - 0.1f, 10, hh + 0.2f), Color.FromArgb(232, 236, 244), Color.FromArgb(110, 118, 134), 90f)) g.FillPath(br, hd);
            using (var pen = new Pen(Color.FromArgb(40, 44, 56), small ? 0.7f : 0.5f)) g.DrawPath(pen, hd);
        }
        g.Restore(st);
    }
    static void Sparks(Graphics g, float cx, float cy, float len, float w, int count) {
        float[] all = { -150, -120, -95, -70, -40 };
        float[] ang = count >= 5 ? all : new float[] { -140, -95, -50 };
        for (int i = 0; i < ang.Length; i++) {
            double a = ang[i] * Math.PI / 180; float l = len * (i % 2 == 0 ? 1f : 0.72f);
            using (var pen = new Pen(Color.FromArgb(255, 236, 120), w) { StartCap = LineCap.Round, EndCap = LineCap.Round })
                g.DrawLine(pen, cx + (float)Math.Cos(a) * 1.6f, cy + (float)Math.Sin(a) * 1.6f, cx + (float)Math.Cos(a) * l, cy + (float)Math.Sin(a) * l);
        }
    }

    public static void DrawApp(Graphics g, int px) {
        bool small = px <= 24;
        using (var bg = RoundRect(1, 1, 30, 30, small ? 3.5f : 4)) {
            using (var br = new LinearGradientBrush(new RectangleF(1, 1, 30, 30), Color.FromArgb(34, 120, 200), Color.FromArgb(14, 50, 110), 90f)) g.FillPath(br, bg);
            if (!small) {
                var old = g.Clip; g.SetClip(bg, CombineMode.Intersect);
                HexBackdrop(g, 2.5f, 1.5f, 27, 29, 46, Color.White);
                g.Clip = old;
            }
            using (var pen = new Pen(Color.FromArgb(10, 36, 80), small ? 0.9f : 0.6f)) g.DrawPath(pen, bg);
        }
        if (small) {
            HotByte(g, new RectangleF(2.5f, 13.5f, 19, 15), 2.2f, true);
            Hammer(g, 21.5f, 10.5f, 1.05f, -38, true);
            Sparks(g, 13, 13, 5.5f, 1.6f, 3);
        } else {
            HotByte(g, new RectangleF(4, 15, 17, 12), 2, false);
            Hammer(g, 22, 12, 1f, -38, false);
            Sparks(g, 14, 14.6f, 6.5f, 0.7f, 5);
        }
    }

    public static void DrawDoc(Graphics g, int px) {
        bool small = px <= 24;
        using (var page = new GraphicsPath()) {
            page.AddPolygon(new[] { new PointF(4, 1), new PointF(21, 1), new PointF(28, 8), new PointF(28, 31), new PointF(4, 31) });
            Shadow(g, page, 0.8f, 0.8f, 90);
            using (var br = new LinearGradientBrush(new RectangleF(4, 1, 24, 30), Color.FromArgb(255, 255, 255), Color.FromArgb(216, 224, 236), 70f)) g.FillPath(br, page);
            if (!small) {
                var old = g.Clip; g.SetClip(page, CombineMode.Intersect);
                HexBackdrop(g, 6, 9.5f, 20, 13, 150, Color.FromArgb(40, 90, 160));
                g.Clip = old;
            } else {
                using (var b = new SolidBrush(Color.FromArgb(120, 140, 180)))
                    for (int i = 0; i < 2; i++) g.FillRectangle(b, 7, 9.5f + i * 3.5f, 16, 1.6f);
            }
            using (var pen = new Pen(Color.FromArgb(80, 86, 96), small ? 0.9f : 0.7f) { LineJoin = LineJoin.Round }) g.DrawPath(pen, page);
        }
        using (var fold = new GraphicsPath()) {
            fold.AddPolygon(new[] { new PointF(21, 1), new PointF(21, 8), new PointF(28, 8) });
            using (var br = new LinearGradientBrush(new RectangleF(21, 1, 7, 7), Color.FromArgb(250, 250, 252), Color.FromArgb(170, 176, 188), 45f)) g.FillPath(br, fold);
            using (var pen = new Pen(Color.FromArgb(80, 86, 96), small ? 0.9f : 0.7f) { LineJoin = LineJoin.Round }) g.DrawPath(pen, fold);
        }
        if (small) {
            HotByte(g, new RectangleF(5, 17, 17, 13), 2, true);
            Hammer(g, 23.5f, 17.5f, 0.8f, -38, true);
        } else {
            HotByte(g, new RectangleF(6, 20, 14, 10), 1.8f, false);
            Hammer(g, 23.5f, 18.5f, 0.75f, -38, false);
            Sparks(g, 14.5f, 19.6f, 4.5f, 0.6f, 3);
        }
    }

    static byte[] Render(bool doc, int size) {
        using (var bmp = new Bitmap(size, size, PixelFormat.Format32bppArgb))
        using (var g = Graphics.FromImage(bmp)) {
            g.SmoothingMode = SmoothingMode.AntiAlias;
            g.PixelOffsetMode = PixelOffsetMode.HighQuality;
            g.CompositingQuality = CompositingQuality.HighQuality;
            g.ScaleTransform(size / 32f, size / 32f);
            if (doc) DrawDoc(g, size); else DrawApp(g, size);
            using (var ms = new MemoryStream()) { bmp.Save(ms, ImageFormat.Png); return ms.ToArray(); }
        }
    }

    public static void Write(string path, bool doc, int[] sizes, string previewDir) {
        var imgs = new List<byte[]>();
        foreach (int s in sizes) {
            byte[] png = Render(doc, s);
            imgs.Add(png);
            if (previewDir != null) File.WriteAllBytes(Path.Combine(previewDir, (doc ? "doc" : "app") + s + ".png"), png);
        }
        using (var f = new BinaryWriter(File.Create(path))) {
            f.Write((short)0); f.Write((short)1); f.Write((short)sizes.Length);
            int offset = 6 + 16 * sizes.Length;
            for (int i = 0; i < sizes.Length; i++) {
                f.Write((byte)(sizes[i] >= 256 ? 0 : sizes[i])); f.Write((byte)(sizes[i] >= 256 ? 0 : sizes[i]));
                f.Write((byte)0); f.Write((byte)0); f.Write((short)1); f.Write((short)32);
                f.Write(imgs[i].Length); f.Write(offset); offset += imgs[i].Length;
            }
            foreach (var b in imgs) f.Write(b);
        }
    }
}
'@
New-Item -ItemType Directory -Force $OutDir | Out-Null
$sizes = [int[]](16, 20, 24, 32, 40, 48, 64, 96, 128, 256)
$preview = $env:ICON_PREVIEW_DIR
[IconMaker]::Write((Join-Path $OutDir 'StirForge.ico'), $false, $sizes, $preview)
[IconMaker]::Write((Join-Path $OutDir 'Doc.ico'), $true, $sizes, $preview)
"生成しました: $OutDir\StirForge.ico・Doc.ico"
