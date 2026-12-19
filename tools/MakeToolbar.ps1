# ツールバーのボタン画像 (54 個) をベクター画で描き、次の 2 つを作る。
#   src\resources\toolbar_color.bmp : 64x60 ドット x 54 個、32 ビット (アルファ付き)。プログラムはこれを縮小して使う
#   src\resources\toolbar.bmp       : 16x15 ドット x 54 個、24 ビット (背景はボタン面の灰色 C0C0C0)。オリジナルと同じ並び・大きさ
# ボタンの並び (番号と機能) はオリジナルと同じ。絵柄は、どのソフトでも使う一般的な図案 (用紙・フロッピー・はさみなど) と、
# 機能の名前から考えた StirForge 独自の図案 (16 進の表・オレンジのカーソル・旗のマークなど)。
# グラデーション・光沢・アンチエイリアス付きのベクター画で、座標は 16x15 の升目単位で書き、4 倍に拡大して描く。
# 使い方: powershell -ExecutionPolicy Bypass -File tools\MakeToolbar.ps1 [-Preview <png>]
#   -Preview を付けると、通常・ダークモードの背景に 2 倍 (32x30) で並べた確認用画像も書き出す。
param([string]$Preview = "")
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$dstColor = Join-Path $root "src\resources\toolbar_color.bmp"
$dstSmall = Join-Path $root "src\resources\toolbar.bmp"

Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.IO;

public static class TbArt {
    const int N = 54, BW = 64, BH = 60, K = 4;
    const float OW = 0.5f;                 // 輪郭線の太さ (升目単位。2 倍表示で 1 ドット)
    static Graphics g;

    // ---- 配色
    const int PAPER1 = 0xFFFFFF, PAPER2 = 0xDCE4F0, PAPERL = 0x5A6A86, FOLD = 0xC3CEDF;
    const int BLUE1 = 0x66B8FF, BLUE2 = 0x1F6CE0, BLUEL = 0x184EA8;
    const int GREEN1 = 0x9AEC8E, GREEN2 = 0x2FA84A, GREENL = 0x1E7634;
    const int RED1 = 0xFF8172, RED2 = 0xD9302A, REDL = 0x961C19;
    const int YEL1 = 0xFFE38A, YEL2 = 0xF5A832, YELL = 0xAE7418;
    const int TEAL1 = 0x6CE0D8, TEAL2 = 0x148E9A, TEALL = 0x0E6670;
    const int MAG1 = 0xFF95E2, MAG2 = 0xD02E9C, MAGL = 0x8A1868;
    const int PUR1 = 0xB070E6, PUR2 = 0x5A289A, PURL = 0x3A1868;
    const int SLATE1 = 0x93A7CC, SLATE2 = 0x46577C, SLATEL = 0x263048;
    const int SILV1 = 0xF4F7FA, SILV2 = 0xA9B4C4, SILVL = 0x667086;
    const int FLOP1 = 0x68A6F0, FLOP2 = 0x2A56B2, FLOPL = 0x1B3C84;
    const int CYAN1 = 0xC4F6FF, CYAN2 = 0x2EB2D8, CYANL = 0x136E8C;
    const int BROWN1 = 0xDDA56A, BROWN2 = 0x8A5328, BROWNL = 0x5A3214;
    const int WINL = 0x3D5A8C;

    static Color C(int rgb, int a = 255) { return Color.FromArgb(a, (rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255); }

    // ---- 形
    static GraphicsPath RR(float x, float y, float w, float h, float r) {
        var p = new GraphicsPath();
        if (r <= 0) { p.AddRectangle(new RectangleF(x, y, w, h)); return p; }
        float d = Math.Min(r * 2, Math.Min(w, h));
        p.AddArc(x, y, d, d, 180, 90); p.AddArc(x + w - d, y, d, d, 270, 90);
        p.AddArc(x + w - d, y + h - d, d, d, 0, 90); p.AddArc(x, y + h - d, d, d, 90, 90);
        p.CloseFigure();
        return p;
    }
    static GraphicsPath Ell(float x, float y, float w, float h) { var p = new GraphicsPath(); p.AddEllipse(x, y, w, h); return p; }
    static GraphicsPath Poly(params float[] xy) {
        var pts = new PointF[xy.Length / 2];
        for (int i = 0; i < pts.Length; i++) pts[i] = new PointF(xy[i * 2], xy[i * 2 + 1]);
        var p = new GraphicsPath(); p.AddPolygon(pts); return p;
    }
    static PointF P(float x, float y) { return new PointF(x, y); }

    // 上から下へのグラデーションで塗り、輪郭を引く
    static void Fill(GraphicsPath p, int top, int bot, int line = -1, float lw = OW) {
        RectangleF b = p.GetBounds();
        using (var br = new LinearGradientBrush(new RectangleF(b.X - 0.05f, b.Y - 0.05f, b.Width + 0.1f, b.Height + 0.1f), C(top), C(bot), LinearGradientMode.Vertical))
            g.FillPath(br, p);
        if (line >= 0) using (var pen = new Pen(C(line), lw) { LineJoin = LineJoin.Round }) g.DrawPath(pen, p);
    }
    // 上半分に白い光沢
    static void Gloss(GraphicsPath p, int alpha = 120) {
        RectangleF b = p.GetBounds();
        GraphicsState st = g.Save();
        g.SetClip(p, CombineMode.Intersect);
        using (var br = new LinearGradientBrush(new RectangleF(b.X, b.Y - 0.05f, b.Width + 0.1f, b.Height * 0.5f + 0.1f), C(0xFFFFFF, alpha), C(0xFFFFFF, 0), LinearGradientMode.Vertical))
            g.FillRectangle(br, b.X, b.Y, b.Width, b.Height * 0.5f);
        g.Restore(st);
    }
    static void Line(float x1, float y1, float x2, float y2, int col, float w) {
        using (var pen = new Pen(C(col), w) { StartCap = LineCap.Round, EndCap = LineCap.Round }) g.DrawLine(pen, x1, y1, x2, y2);
    }
    static void Lines(float x, float y, float w, int n, float gap, int col = 0x8E9CB6, float lw = 0.7f) {
        for (int i = 0; i < n; i++) Line(x, y + i * gap, x + w * (i == n - 1 && n > 1 ? 0.6f : 1f), y + i * gap, col, lw);
    }

    // ---- 矢印: 軸 (折れ線) と矢じり
    static void Shaft(PointF[] pts, float w, int c1, int c2, int cl) {
        var path = new GraphicsPath(); path.AddLines(pts);
        using (var pen = new Pen(C(cl), w + OW * 2) { LineJoin = LineJoin.Round }) g.DrawPath(pen, path);
        RectangleF bb = path.GetBounds(); bb.Inflate(w, w);
        using (var br = new LinearGradientBrush(bb, C(c1), C(c2), LinearGradientMode.Vertical))
        using (var pen = new Pen(br, w) { LineJoin = LineJoin.Round }) g.DrawPath(pen, path);
    }
    static void Head(float x, float y, float dx, float dy, float hl, float hw, int c1, int c2, int cl) {
        float nx = -dy, ny = dx, bx = x - dx * hl, by = y - dy * hl;
        Fill(Poly(bx + nx * hw / 2, by + ny * hw / 2, x, y, bx - nx * hw / 2, by - ny * hw / 2), c1, c2, cl);
    }
    static void Arrow(PointF[] pts, bool both = false, float w = 1.5f, float hl = 2.8f, float hw = 4.2f, int c1 = BLUE1, int c2 = BLUE2, int cl = BLUEL) {
        var sh = (PointF[])pts.Clone();
        int n = pts.Length;
        float ex, ey, sx = 0, sy = 0;
        Dir(pts[n - 2], pts[n - 1], out ex, out ey);
        sh[n - 1] = P(pts[n - 1].X - ex * hl * 0.85f, pts[n - 1].Y - ey * hl * 0.85f);
        if (both) { Dir(pts[1], pts[0], out sx, out sy); sh[0] = P(pts[0].X - sx * hl * 0.85f, pts[0].Y - sy * hl * 0.85f); }
        Shaft(sh, w, c1, c2, cl);
        Head(pts[n - 1].X, pts[n - 1].Y, ex, ey, hl, hw, c1, c2, cl);
        if (both) Head(pts[0].X, pts[0].Y, sx, sy, hl, hw, c1, c2, cl);
    }
    static void Arrow(float x1, float y1, float x2, float y2, float w = 1.5f, float hl = 2.8f, float hw = 4.2f, int c1 = BLUE1, int c2 = BLUE2, int cl = BLUEL) {
        Arrow(new[] { P(x1, y1), P(x2, y2) }, false, w, hl, hw, c1, c2, cl);
    }
    static void Dir(PointF a, PointF b, out float dx, out float dy) {
        dx = b.X - a.X; dy = b.Y - a.Y;
        float l = (float)Math.Sqrt(dx * dx + dy * dy);
        dx /= l; dy /= l;
    }
    // 円弧の矢印 (角度は度。y 下向きなので正の sweep は時計回り)
    static void ArcArrow(float cx, float cy, float r, float start, float sweep, float w = 1.5f, float hl = 2.8f, float hw = 4.2f, int c1 = BLUE1, int c2 = BLUE2, int cl = BLUEL) {
        float headDeg = (float)(hl * 0.85 / r * 180 / Math.PI) * Math.Sign(sweep);
        var pts = new List<PointF>();
        const int steps = 32;
        for (int i = 0; i <= steps; i++) {
            double a = (start + (sweep - headDeg) * i / steps) * Math.PI / 180;
            pts.Add(P(cx + r * (float)Math.Cos(a), cy + r * (float)Math.Sin(a)));
        }
        Shaft(pts.ToArray(), w, c1, c2, cl);
        double e = (start + sweep) * Math.PI / 180;
        PointF tip = P(cx + r * (float)Math.Cos(e), cy + r * (float)Math.Sin(e));
        float dx, dy;
        Dir(pts[pts.Count - 1], tip, out dx, out dy);
        Head(tip.X, tip.Y, dx, dy, hl, hw, c1, c2, cl);
    }

    // ---- 部品
    static GraphicsPath DocPath(float x, float y, float w, float h) {
        float f = Math.Min(w, h) * 0.32f;
        return Poly(x, y, x + w - f, y, x + w, y + f, x + w, y + h, x, y + h);
    }
    static void Doc(float x, float y, float w, float h) {
        float f = Math.Min(w, h) * 0.32f;
        Fill(DocPath(x, y, w, h), PAPER1, PAPER2, PAPERL);
        Fill(Poly(x + w - f, y, x + w - f, y + f, x + w, y + f), 0xFFFFFF, FOLD, PAPERL);
    }
    // 選択範囲 (緑) の付いたドキュメント。from/to は高さに対する割合
    static void DocSel(float x, float y, float w, float h, float from, float to) {
        Doc(x, y, w, h);
        GraphicsPath p = DocPath(x, y, w, h);
        GraphicsState st = g.Save();
        g.SetClip(p, CombineMode.Intersect);
        var band = RR(x, y + h * from, w, h * (to - from), 0);
        Fill(band, GREEN1, GREEN2);
        Gloss(band, 90);
        g.Restore(st);
        float f = Math.Min(w, h) * 0.32f;
        if (from <= 0.01f) Fill(Poly(x + w - f, y, x + w - f, y + f, x + w, y + f), 0xFFFFFF, FOLD, PAPERL);
        using (var pen = new Pen(C(PAPERL), OW) { LineJoin = LineJoin.Round }) g.DrawPath(pen, p);
    }
    static void Floppy(float x, float y, float w, float h) {
        float c = w * 0.16f;
        var body = Poly(x, y, x + w - c, y, x + w, y + c, x + w, y + h, x, y + h);
        Fill(body, FLOP1, FLOP2, FLOPL);
        Gloss(body, 70);
        float sx = x + w * 0.2f, sw = w * 0.56f, sh = h * 0.36f;
        Fill(RR(sx, y + OW * 0.5f, sw, sh, w * 0.03f), SILV1, SILV2, SILVL, OW * 0.8f);
        Fill(RR(sx + sw * 0.62f, y + h * 0.07f, sw * 0.2f, sh * 0.66f, w * 0.02f), 0x46566F, 0x6A7A94);
        Fill(RR(x + w * 0.15f, y + h * 0.5f, w * 0.7f, h * 0.43f, w * 0.05f), 0xFFFFFF, 0xE2E9F4, 0x7A8AA6, OW * 0.8f);
        Lines(x + w * 0.25f, y + h * 0.64f, w * 0.5f, 2, h * 0.14f, 0x9AA9C2, Math.Max(0.45f, w * 0.05f));
    }
    static void Folder(float x, float y, float w, float h, bool open) {
        float t = h * 0.18f;
        Fill(Poly(x, y, x + w * 0.38f, y, x + w * 0.48f, y + t, x + w * 0.93f, y + t, x + w * 0.93f, y + h, x, y + h), 0xF8C860, 0xD68A22, YELL);
        if (open) {
            Fill(RR(x + w * 0.1f, y + h * 0.22f, w * 0.7f, h * 0.6f, 0), 0xFFFFFF, 0xE4EAF3, PAPERL);
            Lines(x + w * 0.2f, y + h * 0.36f, w * 0.48f, 2, h * 0.13f, 0xA0ADC4, 0.55f);
            var front = Poly(x + w * 0.2f, y + h * 0.42f, x + w, y + h * 0.42f, x + w * 0.82f, y + h, x, y + h);
            Fill(front, YEL1, YEL2, YELL); Gloss(front, 90);
        } else {
            var front = RR(x, y + h * 0.3f, w * 0.93f, h * 0.7f, w * 0.04f);
            Fill(front, YEL1, YEL2, YELL); Gloss(front, 90);
        }
    }
    static void Bino(float x, float y, float s) {
        GraphicsState st = g.Save();
        g.TranslateTransform(x, y); g.ScaleTransform(s, s);
        float lw = OW / s;
        Fill(RR(2.0f, 0.6f, 3.6f, 4f, 0.7f), SLATE1, SLATE2, SLATEL, lw);
        Fill(RR(10.4f, 0.6f, 3.6f, 4f, 0.7f), SLATE1, SLATE2, SLATEL, lw);
        Fill(RR(5.2f, 4.2f, 5.6f, 3.4f, 0.8f), SLATE1, SLATE2, SLATEL, lw);
        Fill(Ell(6.9f, 4.9f, 2.2f, 2.2f), 0xE8EEF8, 0x8A99B6, SLATEL, lw * 0.8f);
        var l = RR(0.8f, 3.4f, 5.8f, 11f, 1.6f); var r = RR(9.4f, 3.4f, 5.8f, 11f, 1.6f);
        Fill(l, SLATE1, SLATE2, SLATEL, lw); Fill(r, SLATE1, SLATE2, SLATEL, lw);
        Gloss(l, 90); Gloss(r, 90);
        var le = Ell(1.4f, 9.2f, 4.6f, 4.6f); var re = Ell(10f, 9.2f, 4.6f, 4.6f);
        Fill(le, CYAN1, CYAN2, CYANL, lw); Fill(re, CYAN1, CYAN2, CYANL, lw);
        Fill(Ell(2.3f, 9.9f, 1.6f, 1.3f), 0xFFFFFF, 0xFFFFFF); Fill(Ell(10.9f, 9.9f, 1.6f, 1.3f), 0xFFFFFF, 0xFFFFFF);
        g.Restore(st);
    }
    static void Win(float x, float y, float w, float h, int t1 = BLUE1, int t2 = BLUE2) {
        var fr = RR(x, y, w, h, 0.5f);
        Fill(fr, 0xFFFFFF, 0xE2E9F3);
        float th = Math.Min(2.6f, h * 0.32f);
        GraphicsState st = g.Save();
        g.SetClip(fr, CombineMode.Intersect);
        using (var br = new LinearGradientBrush(new RectangleF(x, y - 0.05f, w, th + 0.1f), C(t1), C(t2), LinearGradientMode.Vertical))
            g.FillRectangle(br, x, y, w, th);
        using (var br = new SolidBrush(C(0xFFFFFF, 70))) g.FillRectangle(br, x, y, w, th * 0.45f);
        g.Restore(st);
        using (var pen = new Pen(C(WINL), OW) { LineJoin = LineJoin.Round }) g.DrawPath(pen, fr);
    }
    static void Ring(float cx, float cy, float r, int c1, int c2, int cl) {
        var p = new GraphicsPath();
        p.AddEllipse(cx - r, cy - r, 2 * r, 2 * r);
        float ri = r * 0.45f;
        p.AddEllipse(cx - ri, cy - ri, 2 * ri, 2 * ri);
        p.FillMode = FillMode.Alternate;
        Fill(p, c1, c2, cl);
        Gloss(p, 130);
    }
    static void TextFit(string s, float x, float y, float w, float h, int c1, int c2, int cl, string font = "Segoe UI") {
        var p = new GraphicsPath();
        using (var ff = new FontFamily(font)) p.AddString(s, ff, (int)FontStyle.Bold, 10, P(0, 0), StringFormat.GenericTypographic);
        RectangleF b = p.GetBounds();
        float sc = Math.Min(w / b.Width, h / b.Height);
        var m = new Matrix();
        m.Translate(x + (w - b.Width * sc) / 2, y + (h - b.Height * sc) / 2);
        m.Scale(sc, sc);
        m.Translate(-b.X, -b.Y);
        p.Transform(m);
        Fill(p, c1, c2, cl, 0.35f);
    }
    static void XMark(float cx, float cy, float r) {
        Line(cx - r, cy - r, cx + r, cy + r, REDL, 1.9f); Line(cx - r, cy + r, cx + r, cy - r, REDL, 1.9f);
        Line(cx - r, cy - r, cx + r, cy + r, 0xF0443A, 1.1f); Line(cx - r, cy + r, cx + r, cy - r, 0xF0443A, 1.1f);
    }
    static void XCircle(float cx, float cy, float r) {
        var c = Ell(cx - r, cy - r, 2 * r, 2 * r);
        Fill(c, RED1, RED2, REDL); Gloss(c, 110);
        float k = r * 0.42f;
        Line(cx - k, cy - k, cx + k, cy + k, 0xFFFFFF, r * 0.32f); Line(cx - k, cy + k, cx + k, cy - k, 0xFFFFFF, r * 0.32f);
    }
    static void Pencil(float x1, float y1, float x2, float y2, float w) {
        float dx, dy; Dir(P(x1, y1), P(x2, y2), out dx, out dy);
        float nx = -dy * w / 2, ny = dx * w / 2, L = (float)Math.Sqrt((x2 - x1) * (x2 - x1) + (y2 - y1) * (y2 - y1));
        float tl = w * 1.3f, el = w * 0.9f;
        float ax = x1 + dx * el, ay = y1 + dy * el, bx = x2 - dx * tl, by = y2 - dy * tl;
        Fill(Poly(x1 + nx, y1 + ny, ax + nx, ay + ny, ax - nx, ay - ny, x1 - nx, y1 - ny), 0xFFB3C6, 0xE0708E, 0x9A3A55);
        Fill(Poly(ax + nx, ay + ny, bx + nx, by + ny, bx - nx, by - ny, ax - nx, ay - ny), 0xFFD35A, 0xE8962A, YELL);
        Fill(Poly(bx + nx, by + ny, x2, y2, bx - nx, by - ny), 0xF6DDBA, 0xD9AE7C, BROWNL);
        Fill(Poly(x2 - dx * tl * 0.35f + nx * 0.35f, y2 - dy * tl * 0.35f + ny * 0.35f, x2, y2, x2 - dx * tl * 0.35f - nx * 0.35f, y2 - dy * tl * 0.35f - ny * 0.35f), 0x404858, 0x202630);
    }
    static void Magnifier(float cx, float cy, float r) {
        Line(cx + r * 0.7f, cy + r * 0.7f, cx + r * 1.9f, cy + r * 1.9f, BROWNL, 2.4f);
        Line(cx + r * 0.7f, cy + r * 0.7f, cx + r * 1.9f, cy + r * 1.9f, 0xB57A40, 1.4f);
        var lens = Ell(cx - r, cy - r, 2 * r, 2 * r);
        Fill(lens, 0xE6FAFF, 0x7FD2EA);
        Gloss(lens, 160);
        using (var pen = new Pen(C(SLATE2), 1.0f)) g.DrawEllipse(pen, cx - r, cy - r, 2 * r, 2 * r);
    }
    static void Printer(float paper1, float paper2) {
        Fill(RR(4f, 0.6f, 8f, 5.6f, 0.2f), 0xFFFFFF, 0xE6ECF4, PAPERL);
        Lines(5.4f, 2.2f, 5.2f, 2, 1.4f, 0xA0ADC4, 0.6f);
        var body = RR(0.8f, 5f, 14.4f, 6.6f, 1.2f);
        Fill(body, 0xC9D2DF, 0x6E7A8E, 0x404A5C); Gloss(body, 140);
        Fill(RR(2.6f, 6.4f, 10.8f, 1f, 0.4f), 0x3A4456, 0x566276);
        Fill(Ell(12.2f, 8.6f, 1.5f, 1.5f), GREEN1, GREEN2, GREENL, 0.3f);
        var outp = Poly(3f, 10.2f, 13f, 10.2f, 14f, 14.4f, 2f, 14.4f);
        Fill(outp, (int)paper1, (int)paper2, PAPERL);
    }
    static void Clipboard(float x, float y, float w, float h) {
        var board = RR(x, y + 1f, w, h - 1f, 0.9f);
        Fill(board, BROWN1, BROWN2, BROWNL); Gloss(board, 70);
        Fill(RR(x + w * 0.14f, y + 2.6f, w * 0.72f, h - 3.8f, 0.2f), 0xFFFFFF, 0xE6ECF4, PAPERL, 0.4f);
        Fill(RR(x + w * 0.28f, y, w * 0.44f, 2.6f, 0.7f), SILV1, SILV2, SILVL);
    }

    // ---- StirForge 独自の部品 (アプリのアイコンと同じ考え方: データは 16 進の表、注目位置はオレンジ、マークは旗)
    const int ORG1 = 0xFFD870, ORG2 = 0xF0781E, ORGL = 0x9A3A08;
    const int SEL1 = 0x7DBBFF, SEL2 = 0x2F74DC;
    const int DIFF1 = 0xFF8A80, DIFF2 = 0xD8362E;

    // 16 進ダンプの表示 (暗い地に 3 列 x rows 行のセル)。selFrom..selTo 行は選択 (青)、diffRow 行は相違 (赤)、
    // hotRow/hotCol のセルはカーソル位置 (オレンジ)
    static void HexPanel(float x, float y, float w, float h, int selFrom = -1, int selTo = -1, int hotRow = -1, int hotCol = -1, int diffRow = -1, int rows = 4) {
        var body = RR(x, y, w, h, 0.8f);
        Fill(body, 0x3E4C6E, 0x1C2438, 0x10172A);
        float pad = 0.9f, gap = 0.55f;
        float rh = (h - pad * 2) / rows, cw = (w - pad * 2 - gap * 2) / 3;
        GraphicsState st = g.Save(); g.SetClip(body, CombineMode.Intersect);
        for (int r = 0; r < rows; r++) {
            float ry = y + pad + r * rh;
            bool sel = r >= selFrom && r <= selTo, diff = r == diffRow;
            if (sel || diff) Fill(RR(x + 0.45f, ry + 0.12f, w - 0.9f, rh - 0.24f, 0.35f), diff ? DIFF1 : SEL1, diff ? DIFF2 : SEL2);
            for (int c = 0; c < 3; c++) {
                float cx = x + pad + c * (cw + gap);
                if (r == hotRow && c == hotCol) { var hc = RR(cx - 0.25f, ry + 0.15f, cw + 0.5f, rh - 0.3f, 0.5f); Fill(hc, ORG1, ORG2, ORGL, 0.35f); Gloss(hc, 100); continue; }
                Fill(RR(cx, ry + rh * 0.32f, cw, rh * 0.36f, 0.3f), sel || diff ? 0xFFFFFF : 0xD6E2F6, sel || diff ? 0xE6EEFA : 0x97ACD2);
            }
        }
        g.Restore(st);
        using (var pen = new Pen(C(0x10172A), OW) { LineJoin = LineJoin.Round }) g.DrawPath(pen, body);
    }
    // 丸い印 (kind: 0 下向き、1 上向き、2 右向き、3 ≠)
    static void Badge(float cx, float cy, float r, int kind, int c1 = ORG1, int c2 = ORG2, int cl = ORGL) {
        var c = Ell(cx - r, cy - r, 2 * r, 2 * r);
        Fill(c, c1, c2, cl); Gloss(c, 110);
        float k = r * 0.48f, lw = r * 0.34f;
        using (var pen = new Pen(Color.White, lw) { StartCap = LineCap.Round, EndCap = LineCap.Round, LineJoin = LineJoin.Round }) {
            if (kind == 0) g.DrawLines(pen, new[] { P(cx - k, cy - k * 0.45f), P(cx, cy + k * 0.55f), P(cx + k, cy - k * 0.45f) });
            if (kind == 1) g.DrawLines(pen, new[] { P(cx - k, cy + k * 0.45f), P(cx, cy - k * 0.55f), P(cx + k, cy + k * 0.45f) });
            if (kind == 2) g.DrawLines(pen, new[] { P(cx - k * 0.45f, cy - k), P(cx + k * 0.55f, cy), P(cx - k * 0.45f, cy + k) });
            if (kind == 3) { g.DrawLine(pen, cx - k, cy - k * 0.42f, cx + k, cy - k * 0.42f); g.DrawLine(pen, cx - k, cy + k * 0.42f, cx + k, cy + k * 0.42f); g.DrawLine(pen, cx + k * 0.5f, cy - k * 1.05f, cx - k * 0.5f, cy + k * 1.05f); }
        }
    }
    // 端の線に当たる矢印 (上向きなら上端に線)
    static void BarArrow(float cx, float top, float bottom, bool up) {
        float bw = 2.6f;
        if (up) { Line(cx - bw, top, cx + bw, top, BLUEL, 1.9f); Line(cx - bw, top, cx + bw, top, BLUE1, 1.0f); Arrow(cx, bottom, cx, top + 1.3f); }
        else { Line(cx - bw, bottom, cx + bw, bottom, BLUEL, 1.9f); Line(cx - bw, bottom, cx + bw, bottom, BLUE1, 1.0f); Arrow(cx, top, cx, bottom - 1.3f); }
    }
    // 旗 (マーク)。label があれば布に白で描く
    static void Flag(float x, float y, float h, float w, int c1, int c2, int cl, string label = null) {
        Line(x, y, x, y + h, SLATEL, 1.3f); Line(x, y, x, y + h, SILV1, 0.55f);
        Fill(Ell(x - 0.8f, y - 0.6f, 1.6f, 1.6f), YEL1, YEL2, YELL, 0.3f);
        float ch = h * 0.52f;
        var cloth = Poly(x + 0.5f, y + 0.6f, x + 0.5f + w, y + 0.6f, x + 0.5f + w - w * 0.22f, y + 0.6f + ch / 2, x + 0.5f + w, y + 0.6f + ch, x + 0.5f, y + 0.6f + ch);
        Fill(cloth, c1, c2, cl); Gloss(cloth, 110);
        if (label != null) TextFit(label, x + 1.1f, y + 1.3f, w * 0.62f, ch - 1.4f, 0xFFFFFF, 0xE8EEF6, -1);
    }
    // 小さな値のセル (置換などで使う)
    static void Chip(float x, float y, float w, float h, string text, bool hot) {
        var p = RR(x, y, w, h, 0.9f);
        if (hot) Fill(p, ORG1, ORG2, ORGL); else Fill(p, 0xFFFFFF, 0xD6E0EE, PAPERL);
        Gloss(p, 100);
        TextFit(text, x + w * 0.2f, y + h * 0.18f, w * 0.6f, h * 0.64f, hot ? 0x7A1E00 : 0x24406E, hot ? 0x4A1000 : 0x14284A, -1, "Consolas");
    }
    static void Lock(float x, float y, float w, float h) {
        using (var pen = new Pen(C(SILVL), w * 0.26f)) g.DrawArc(pen, x + w * 0.2f, y, w * 0.6f, h * 0.72f, 180, 180);
        using (var pen = new Pen(C(SILV1), w * 0.12f)) g.DrawArc(pen, x + w * 0.2f, y, w * 0.6f, h * 0.72f, 180, 180);
        var body = RR(x, y + h * 0.4f, w, h * 0.6f, w * 0.12f);
        Fill(body, YEL1, YEL2, YELL); Gloss(body, 120);
        Fill(Ell(x + w * 0.4f, y + h * 0.55f, w * 0.2f, w * 0.2f), 0x5A3A10, 0x3A2408);
        Fill(RR(x + w * 0.46f, y + h * 0.6f, w * 0.08f, h * 0.22f, 0), 0x5A3A10, 0x3A2408);
    }
    static void Eraser(float cx, float cy, float s) {
        GraphicsState st = g.Save(); g.TranslateTransform(cx, cy); g.RotateTransform(-35);
        Fill(RR(-s, -s * 0.42f, s * 2, s * 0.84f, s * 0.18f), 0xFFB8C8, 0xE0607E, 0x9A3A55);
        Fill(RR(-s, -s * 0.42f, s * 0.7f, s * 0.84f, s * 0.18f), 0xC8E4FF, 0x6FA8E8, BLUEL);
        g.Restore(st);
    }
    static void Bucket(float x, float y, float s) {
        GraphicsState st = g.Save(); g.TranslateTransform(x, y); g.ScaleTransform(s, s);
        Fill(Ell(3.4f, 7.4f, 3.2f, 2.2f), SEL1, SEL2, BLUEL, OW / s);
        var b = Poly(0f, 1.4f, 5.2f, 1.4f, 4.4f, 7f, 0.8f, 7f);
        Fill(b, SILV1, SILV2, SILVL, OW / s); Gloss(b, 120);
        Fill(Ell(0f, 0.6f, 5.2f, 1.6f), SEL1, SEL2, BLUEL, OW / s);
        using (var pen = new Pen(C(SLATEL), 0.6f / s)) g.DrawArc(pen, 0.2f, -1.6f, 4.8f, 4f, 200, 140);
        g.Restore(st);
    }
    static void Tag(float x, float y, float w, float h) {
        var t = Poly(x, y + h * 0.5f, x + w * 0.28f, y, x + w, y, x + w, y + h, x + w * 0.28f, y + h);
        Fill(t, YEL1, YEL2, YELL); Gloss(t, 110);
        Fill(Ell(x + w * 0.16f, y + h * 0.38f, h * 0.24f, h * 0.24f), 0xFFFFFF, 0xE6ECF4, YELL, 0.3f);
        Lines(x + w * 0.42f, y + h * 0.36f, w * 0.46f, 2, h * 0.28f, 0x8A5A10, 0.6f);
    }

    // ---- 各ボタン (番号は機能の並び。オリジナルと同じ番号・同じ機能)
    // 0・3・6・7・16〜20・35〜39・49・53 は一般的な図案、それ以外は機能の名前から考えた StirForge 独自の図案
    static void Draw(int i) {
        switch (i) {
        case 0: Doc(2.5f, 0.6f, 11f, 14f); Lines(4.6f, 6f, 6.8f, 4, 2f); break;                         // 新規作成
        case 1: {                                                                                           // 開く: フォルダから用紙が出てくる
            float x = 0.4f, y = 4.2f, w = 14.6f, h = 10.4f, t = h * 0.18f;
            Fill(Poly(x, y, x + w * 0.38f, y, x + w * 0.48f, y + t, x + w * 0.93f, y + t, x + w * 0.93f, y + h, x, y + h), 0xF8C860, 0xD68A22, YELL);
            Doc(3.6f, 0.4f, 8f, 10.4f); Lines(5f, 4.6f, 4.6f, 3, 1.7f);
            var front = Poly(x, y + h * 0.42f, x + w * 0.93f, y + h * 0.42f, x + w * 0.93f, y + h, x, y + h);
            Fill(front, YEL1, YEL2, YELL); Gloss(front, 90);
            break;
        }
        case 2: Folder(0.4f, 1.6f, 13.6f, 11f, false); XCircle(11.8f, 11.2f, 3.6f); break;                 // 閉じる: フォルダに閉じる印
        case 3: Floppy(1.2f, 0.8f, 13.6f, 13.6f); break;                                                   // 上書き保存
        case 4: Floppy(0.4f, 0.4f, 11.6f, 11.6f); Tag(6.6f, 8.4f, 9f, 6.2f); break;                        // 名前を付けて保存: 名札
        case 5: Floppy(0.4f, 0.4f, 12f, 12f); XCircle(11.8f, 11.2f, 3.6f); break;                          // 保存して閉じる
        case 6: Floppy(5f, 0.3f, 10.4f, 10.4f); Floppy(2.8f, 2.3f, 10.4f, 10.4f); Floppy(0.6f, 4.3f, 10.4f, 10.4f); break;   // 全て保存
        case 7: Printer(0xFFFFFF, 0xE4EAF3); break;                                                         // (印刷: 未使用)
        case 8: {                                                                                           // 終了: 枠から外へ出る矢印
            using (var pen = new Pen(C(SLATEL), 2.2f) { LineJoin = LineJoin.Round, StartCap = LineCap.Round, EndCap = LineCap.Round })
                g.DrawLines(pen, new[] { P(9.6f, 4.2f), P(9.6f, 1.2f), P(1.2f, 1.2f), P(1.2f, 13.8f), P(9.6f, 13.8f), P(9.6f, 10.8f) });
            using (var pen = new Pen(C(SILV1), 1.0f) { LineJoin = LineJoin.Round, StartCap = LineCap.Round, EndCap = LineCap.Round })
                g.DrawLines(pen, new[] { P(9.6f, 4.2f), P(9.6f, 1.2f), P(1.2f, 1.2f), P(1.2f, 13.8f), P(9.6f, 13.8f), P(9.6f, 10.8f) });
            Arrow(4.6f, 7.5f, 15.6f, 7.5f, 2.2f, 3.8f, 6.4f, RED1, RED2, REDL);
            break;
        }
        case 9: BarArrow(3f, 1.2f, 14.4f, true); HexPanel(6.4f, 0.6f, 9.2f, 13.8f, -1, -1, 0, 0); break;   // ファイルの先頭へ
        case 10: BarArrow(3f, 0.6f, 13.8f, false); HexPanel(6.4f, 0.6f, 9.2f, 13.8f, -1, -1, 3, 2); break; // ファイルの最後へ
        case 11: {                                                                                          // 指定アドレスへ: 照準
            HexPanel(0.4f, 0.6f, 11.6f, 13.8f);
            float cx = 11.2f, cy = 9.6f, r = 3.6f;
            using (var pen = new Pen(C(REDL), 1.6f)) g.DrawEllipse(pen, cx - r, cy - r, 2 * r, 2 * r);
            using (var pen = new Pen(C(0xFF5A4E), 0.9f)) g.DrawEllipse(pen, cx - r, cy - r, 2 * r, 2 * r);
            foreach (var d in new[] { P(0, -1), P(0, 1), P(-1, 0), P(1, 0) }) {
                Line(cx + d.X * r * 0.45f, cy + d.Y * r * 0.45f, cx + d.X * r * 1.35f, cy + d.Y * r * 1.35f, REDL, 1.4f);
                Line(cx + d.X * r * 0.45f, cy + d.Y * r * 0.45f, cx + d.X * r * 1.35f, cy + d.Y * r * 1.35f, 0xFF5A4E, 0.7f);
            }
            Fill(Ell(cx - 0.8f, cy - 0.8f, 1.6f, 1.6f), 0xFF8A80, REDL);
            break;
        }
        case 12: HexPanel(0.4f, 0.6f, 12.4f, 13.8f, -1, -1, 2, 1); Pencil(15.4f, 1.2f, 7.4f, 8.8f, 2.4f); break;   // 最終変更位置へ: 書いた所
        case 13: BarArrow(3f, 1.2f, 14.4f, true); HexPanel(6.4f, 0.6f, 9.2f, 13.8f, 0, 1); break;          // 選択: 先頭まで
        case 14: BarArrow(3f, 0.6f, 13.8f, false); HexPanel(6.4f, 0.6f, 9.2f, 13.8f, 2, 3); break;         // 選択: 最後まで
        case 15:                                                                                            // 全て選択: 全体を点線で囲む
            HexPanel(1.4f, 1.4f, 13.2f, 12.2f, 0, 3);
            using (var pen = new Pen(C(ORG2), 0.8f) { DashPattern = new[] { 2f, 1.4f } }) g.DrawRectangle(pen, 0.5f, 0.5f, 15f, 14f);
            break;
        case 16: ArcArrow(8.6f, 9.4f, 5.4f, 15, -195, 1.8f, 3.2f, 4.8f); break;                            // 元に戻す
        case 17: ArcArrow(7.4f, 9.4f, 5.4f, 165, 195, 1.8f, 3.2f, 4.8f); break;                            // やり直し
        case 18: {                                                                                          // 切り取り
            Fill(Poly(4.6f, 9.6f, 6.2f, 10.2f, 11.4f, 0.6f, 10.6f, 0.4f), SILV1, SILV2, SILVL);
            Fill(Poly(11.4f, 9.6f, 9.8f, 10.2f, 4.6f, 0.6f, 5.4f, 0.4f), SILV1, SILV2, SILVL);
            Fill(Ell(7.3f, 5.6f, 1.4f, 1.4f), 0xE8EEF6, 0x7A869A, SILVL, 0.3f);
            Ring(4.2f, 11.6f, 3f, RED1, RED2, REDL); Ring(11.8f, 11.6f, 3f, RED1, RED2, REDL);
            break;
        }
        case 19: Doc(0.8f, 0.6f, 8.6f, 10.6f); Lines(2.4f, 5f, 4.8f, 3, 1.8f); Doc(6.4f, 4f, 8.8f, 10.8f); Lines(8f, 8.4f, 5f, 3, 1.8f); break;   // コピー
        case 20: Clipboard(0.6f, 0.4f, 10.6f, 14f); Doc(7.6f, 6f, 7.6f, 8.6f); Lines(9f, 9.6f, 4.4f, 2, 1.8f); break;   // 貼り付け
        case 21: HexPanel(0.4f, 0.6f, 11.4f, 12.6f); Lock(8.8f, 5.8f, 6.8f, 9f); break;                    // 編集禁止: 錠
        case 22: {                                                                                          // 挿入/上書き: セルの間のカーソル
            Chip(0.4f, 4.4f, 6f, 8.6f, "0", false); Chip(9.6f, 4.4f, 6f, 8.6f, "1", false);
            Line(8f, 2.6f, 8f, 14.6f, ORGL, 2f); Line(8f, 2.6f, 8f, 14.6f, ORG2, 1.1f);
            Line(6.6f, 2.6f, 9.4f, 2.6f, ORGL, 1.4f); Line(6.6f, 14.6f, 9.4f, 14.6f, ORGL, 1.4f);
            Line(6.6f, 2.6f, 9.4f, 2.6f, ORG1, 0.7f); Line(6.6f, 14.6f, 9.4f, 14.6f, ORG1, 0.7f);
            break;
        }
        case 23: {                                                                                          // 数値/文字: 斜めに分けた「0F」と「A」
            var tile = RR(0.5f, 0.5f, 15f, 14f, 1.2f);
            GraphicsState st = g.Save(); g.SetClip(tile, CombineMode.Intersect);
            Fill(Poly(0.5f, 0.5f, 15.5f, 0.5f, 0.5f, 14.5f), ORG1, ORG2);
            Fill(Poly(15.5f, 0.5f, 15.5f, 14.5f, 0.5f, 14.5f), SEL1, SEL2);
            g.Restore(st);
            using (var pen = new Pen(Color.White, 0.8f)) g.DrawLine(pen, 15.5f, 0.5f, 0.5f, 14.5f);
            using (var pen = new Pen(C(SLATEL), OW)) g.DrawPath(pen, tile);
            TextFit("0F", 1.4f, 1.6f, 7f, 4.8f, 0x7A1E00, 0x4A1000, -1, "Consolas");
            TextFit("A", 9.4f, 7.6f, 5f, 6f, 0xFFFFFF, 0xE6EEFA, -1);
            break;
        }
        case 24: HexPanel(0.4f, 0.6f, 11.6f, 13.8f, 1, 2); Eraser(12.2f, 11.4f, 3.6f); break;              // 選択範囲の削除: 消しゴム
        case 25: HexPanel(0.4f, 0.6f, 11.6f, 13.8f, 1, 2); Bucket(9.6f, 5.4f, 1.05f); break;              // 選択範囲の初期化: 塗りつぶし
        case 26: Floppy(0.6f, 3.2f, 11.2f, 11.2f); ArcArrow(10.6f, 5.6f, 4f, 40, -250, 1.5f, 2.8f, 4.2f, ORG1, ORG2, ORGL); break;   // 編集前に戻す
        case 27:                                                                                            // 構造体編集: { } と項目
            TextFit("{", 0.2f, 0.6f, 4f, 13.8f, ORG1, ORG2, ORGL, "Consolas");
            TextFit("}", 11.8f, 0.6f, 4f, 13.8f, ORG1, ORG2, ORGL, "Consolas");
            for (int k = 0; k < 3; k++) {
                float yy = 3.2f + k * 4.2f;
                Fill(RR(4.6f, yy - 1f, 2.4f, 2f, 0.4f), k == 1 ? SEL1 : TEAL1, k == 1 ? SEL2 : TEAL2, k == 1 ? BLUEL : TEALL, 0.35f);
                Line(7.8f, yy, 11f, yy, 0x6A7A96, 1.1f);
            }
            break;
        case 28: Magnifier(6.2f, 6f, 4.6f); break;                                                         // 検索
        case 29: Magnifier(5.4f, 6.4f, 4f); Badge(12.4f, 3.6f, 3.4f, 3, DIFF1, DIFF2, REDL); break;        // 不一致検索
        case 30: Magnifier(5.4f, 6.4f, 4f); Badge(12.4f, 3.6f, 3.4f, 0); break;                           // 次を検索
        case 31: Magnifier(5.4f, 6.4f, 4f); Badge(12.4f, 3.6f, 3.4f, 1); break;                           // 前を検索
        case 32:                                                                                            // 置換: A を B に
            Chip(0.4f, 0.4f, 7.2f, 7.2f, "A", false); Chip(8.4f, 7.4f, 7.2f, 7.2f, "B", true);
            ArcArrow(8.2f, 7.6f, 5.2f, 200, -110, 1.3f, 2.4f, 3.6f, GREEN1, GREEN2, GREENL);
            break;
        case 33: HexPanel(0.4f, 0.6f, 7.2f, 13.8f, -1, -1, -1, -1, 1); HexPanel(8.4f, 0.6f, 7.2f, 13.8f, -1, -1, -1, -1, 1); break;   // 比較: 同じ行が違う
        case 34:                                                                                            // ファイル内検索: 複数のファイルを探す
            Doc(0.4f, 0.4f, 7f, 9f); Doc(2.4f, 1.8f, 7f, 9f); Doc(4.4f, 3.2f, 7f, 9f); Lines(5.8f, 7.2f, 4f, 2, 1.7f);
            Magnifier(10.2f, 8.4f, 2.8f); break;
        case 35: Win(0.4f, 0.6f, 10f, 7.6f, TEAL1, TEAL2); Win(5.2f, 6.2f, 10.4f, 8.4f); break;            // 新しいウィンドウ
        case 36: Win(0.4f, 0.4f, 9.4f, 6.6f, TEAL1, TEAL2); Win(3.2f, 3.6f, 9.4f, 6.6f, GREEN1, GREEN2); Win(6f, 6.8f, 9.6f, 7.8f); break;   // 重ねて表示
        case 37: Win(0.4f, 0.6f, 15.2f, 6.6f, TEAL1, TEAL2); Win(0.4f, 7.8f, 15.2f, 6.6f); break;          // 上下に並べる
        case 38: Win(0.4f, 0.6f, 7.4f, 13.8f, TEAL1, TEAL2); Win(8.2f, 0.6f, 7.4f, 13.8f); break;          // 左右に並べる
        case 39: Win(0.4f, 0.6f, 15.2f, 13.8f);                                                            // アイコンの整列
            for (int k = 0; k < 3; k++) { var sq = RR(2.4f + k * 4f, 9.4f, 3f, 3f, 0.4f); Fill(sq, YEL1, YEL2, YELL); Gloss(sq); }
            break;
        case 40: Win(0.4f, 0.4f, 10.6f, 8.4f, TEAL1, TEAL2); Win(3.8f, 4.2f, 10.8f, 9.6f); Badge(12.4f, 11.6f, 3.2f, 2); break;   // 次のウィンドウ
        case 41:                                                                                            // ウィンドウ一覧: 縦に並んだウィンドウ
            for (int k = 0; k < 3; k++) { Win(0.4f + k * 1.1f, 0.5f + k * 4.8f, 13f, 4.2f, k == 0 ? TEAL1 : BLUE1, k == 0 ? TEAL2 : BLUE2); Line(2f + k * 1.1f, 3.4f + k * 4.8f, 8f + k * 1.1f, 3.4f + k * 4.8f, 0x8E9CB6, 0.6f); }
            break;
        case 42: Win(0.4f, 0.6f, 15.2f, 13.8f); Arrow(new[] { P(3.6f, 5.4f), P(12.6f, 13f) }, true, 1.4f, 2.6f, 4f, ORG1, ORG2, ORGL); break;   // ウィンドウサイズ調整
        case 43: Flag(4f, 0.6f, 14f, 9.6f, RED1, RED2, REDL); break;                                         // マーク
        case 44: Flag(2.6f, 0.6f, 14f, 7.4f, RED1, RED2, REDL); Badge(12.4f, 11.4f, 3.4f, 0, SEL1, SEL2, BLUEL); break;   // 次のマーク
        case 45: Flag(2.6f, 0.6f, 14f, 7.4f, RED1, RED2, REDL); Badge(12.4f, 11.4f, 3.4f, 1, SEL1, SEL2, BLUEL); break;   // 前のマーク
        case 46: {                                                                                          // マーク一覧: 旗の一覧
            Fill(RR(0.6f, 0.6f, 14.8f, 13.8f, 0.8f), 0xFFFFFF, 0xE2E9F3, PAPERL);
            int[,] cols = { { RED1, RED2, REDL }, { GREEN1, GREEN2, GREENL }, { BLUE1, BLUE2, BLUEL } };
            for (int k = 0; k < 3; k++) {
                float yy = 1.6f + k * 4.3f;
                Line(2.4f, yy, 2.4f, yy + 3.4f, SLATEL, 0.7f);
                Fill(Poly(2.7f, yy + 0.1f, 6.4f, yy + 0.1f, 5.4f, yy + 1f, 6.4f, yy + 1.9f, 2.7f, yy + 1.9f), cols[k, 0], cols[k, 1], cols[k, 2], 0.3f);
                Line(7.6f, yy + 1.5f, 13.8f, yy + 1.5f, 0x8E9CB6, 0.7f);
            }
            break;
        }
        case 47: {                                                                                          // ツール実行: 実行ボタン付きの暗い窓
            Win(0.4f, 0.6f, 15.2f, 13.8f, SLATE1, SLATE2);
            Fill(RR(0.9f, 3.4f, 14.2f, 10.5f, 0.3f), 0x26304A, 0x141A2A);
            var play = Poly(4.4f, 5.4f, 11.2f, 8.65f, 4.4f, 11.9f);
            Fill(play, GREEN1, GREEN2, GREENL); Gloss(play, 110);
            break;
        }
        case 48: {                                                                                          // ヘルプ: 青い丸に「?」
            var c = Ell(0.8f, 0.3f, 14.4f, 14.4f);
            Fill(c, BLUE1, BLUE2, BLUEL); Gloss(c, 120);
            TextFit("?", 4.6f, 2.6f, 6.8f, 9.8f, 0xFFFFFF, 0xE6EEFA, -1);
            break;
        }
        case 49: Doc(0.8f, 0.6f, 9.6f, 14f); Lines(2.6f, 5.6f, 5.4f, 3, 2f); Magnifier(10.4f, 8.6f, 3f); break;   // (印刷プレビュー: 未使用)
        case 50: Flag(4f, 0.6f, 14f, 9.6f, GREEN1, GREEN2, GREENL, "2"); break;                             // マーク 2
        case 51: Flag(4f, 0.6f, 14f, 9.6f, BLUE1, BLUE2, BLUEL, "3"); break;                                // マーク 3
        case 52:                                                                                            // ファイルダンプ: 表示内容を文書に書き出す
            Doc(7.6f, 4.6f, 7.8f, 10f); Lines(9.2f, 8.6f, 4.6f, 3, 1.8f);
            HexPanel(0.4f, 0.4f, 8.8f, 8f, -1, -1, -1, -1, -1, 3);
            Arrow(new[] { P(4.6f, 9.4f), P(4.6f, 12.6f), P(7f, 12.6f) }, false, 1.3f, 2.4f, 3.6f, ORG1, ORG2, ORGL);
            break;
        case 53: Printer(0xB4F0AE, 0x52C060); break;                                                        // (印刷: 未使用)
        }
    }

    // 1 個描いて、右下に柔らかい影を付ける
    static Bitmap DrawOne(int i) {
        var art = new Bitmap(BW, BH, PixelFormat.Format32bppArgb);
        using (g = Graphics.FromImage(art)) {
            g.SmoothingMode = SmoothingMode.AntiAlias;
            g.PixelOffsetMode = PixelOffsetMode.HighQuality;
            g.CompositingQuality = CompositingQuality.HighQuality;
            g.ScaleTransform(K, K);
            Draw(i);
        }
        var outBmp = new Bitmap(BW, BH, PixelFormat.Format32bppArgb);
        // 影: アルファを (2,2) ずらしてぼかす
        float[,] a = new float[BW, BH], s = new float[BW, BH];
        for (int y = 0; y < BH; y++) for (int x = 0; x < BW; x++) a[x, y] = art.GetPixel(x, y).A / 255f;
        const int R = 2;
        for (int y = 0; y < BH; y++)
            for (int x = 0; x < BW; x++) {
                float sum = 0; int cnt = 0;
                for (int dy = -R; dy <= R; dy++)
                    for (int dx = -R; dx <= R; dx++) {
                        int sx = x - 2 + dx, sy = y - 2 + dy; cnt++;
                        if (sx >= 0 && sy >= 0 && sx < BW && sy < BH) sum += a[sx, sy];
                    }
                s[x, y] = sum / cnt * 0.28f;
            }
        for (int y = 0; y < BH; y++)
            for (int x = 0; x < BW; x++) {
                Color c = art.GetPixel(x, y);
                float fa = c.A / 255f, sa = s[x, y] * (1 - fa), oa = fa + sa;
                if (oa <= 0) { outBmp.SetPixel(x, y, Color.FromArgb(0, 0, 0, 0)); continue; }
                int r = (int)Math.Round((c.R * fa + 20 * sa) / oa), gg = (int)Math.Round((c.G * fa + 26 * sa) / oa), b = (int)Math.Round((c.B * fa + 44 * sa) / oa);
                outBmp.SetPixel(x, y, Color.FromArgb((int)Math.Round(oa * 255), r, gg, b));
            }
        art.Dispose();
        return outBmp;
    }

    // 面積平均で縮小し、背景色に合成 (確認用・小サイズ用)
    static void Downscale(Bitmap src, int sx0, int sw, int sh, Bitmap dst, int dx0, int dw, int dh, Color bg) {
        float fx = (float)sw / dw, fy = (float)sh / dh;
        for (int ty = 0; ty < dh; ty++)
            for (int tx = 0; tx < dw; tx++) {
                double r = 0, gg = 0, b = 0, n = 0;
                for (int y = (int)(ty * fy); y < (int)((ty + 1) * fy); y++)
                    for (int x = (int)(tx * fx); x < (int)((tx + 1) * fx); x++) {
                        Color c = src.GetPixel(sx0 + x, y); double al = c.A / 255.0;
                        r += c.R * al + bg.R * (1 - al); gg += c.G * al + bg.G * (1 - al); b += c.B * al + bg.B * (1 - al); n++;
                    }
                dst.SetPixel(dx0 + tx, ty, Color.FromArgb((int)(r / n + 0.5), (int)(gg / n + 0.5), (int)(b / n + 0.5)));
            }
    }

    public static void Run(string dstColor, string dstSmall, string previewPath) {
        var all = new Bitmap(BW * N, BH, PixelFormat.Format32bppArgb);
        using (var ga = Graphics.FromImage(all)) {
            ga.CompositingMode = CompositingMode.SourceCopy;
            for (int i = 0; i < N; i++) using (Bitmap one = DrawOne(i)) ga.DrawImageUnscaled(one, i * BW, 0);
        }
        SaveBmp32(all, dstColor);
        var small = new Bitmap(16 * N, 15, PixelFormat.Format24bppRgb);
        for (int i = 0; i < N; i++) Downscale(all, i * BW, BW, BH, small, i * 16, 16, 15, Color.FromArgb(192, 192, 192));
        SaveBmp24(small, dstSmall);
        small.Dispose();
        if (!string.IsNullOrEmpty(previewPath)) {
            // 2 倍 (32x30) で 1 行 18 個、通常の背景と暗い背景に並べる
            const int per = 18, cw = 36, ch = 34;
            int rows = (N + per - 1) / per;
            var pv = new Bitmap(per * cw, rows * ch * 2, PixelFormat.Format24bppRgb);
            using (var gp = Graphics.FromImage(pv)) {
                gp.FillRectangle(new SolidBrush(Color.FromArgb(240, 240, 240)), 0, 0, per * cw, rows * ch);
                gp.FillRectangle(new SolidBrush(Color.FromArgb(32, 32, 32)), 0, rows * ch, per * cw, rows * ch);
            }
            var tmp = new Bitmap(32, 30, PixelFormat.Format24bppRgb);
            for (int half = 0; half < 2; half++)
                for (int i = 0; i < N; i++) {
                    Color bg = half == 0 ? Color.FromArgb(240, 240, 240) : Color.FromArgb(32, 32, 32);
                    Downscale(all, i * BW, BW, BH, tmp, 0, 32, 30, bg);
                    int ox = (i % per) * cw + 2, oy = half * rows * ch + (i / per) * ch + 2;
                    for (int y = 0; y < 30; y++) for (int x = 0; x < 32; x++) pv.SetPixel(ox + x, oy + y, tmp.GetPixel(x, y));
                }
            pv.Save(previewPath, ImageFormat.Png);
            pv.Dispose(); tmp.Dispose();
        }
        all.Dispose();
    }

    // 32 ビット BI_RGB (アルファは乗算なし)、下から上の並び
    static void SaveBmp32(Bitmap b, string path) {
        int w = b.Width, h = b.Height, size = w * 4 * h;
        using (var fs = new FileStream(path, FileMode.Create))
        using (var bw = new BinaryWriter(fs)) {
            bw.Write((ushort)0x4D42); bw.Write(14 + 40 + size); bw.Write(0); bw.Write(14 + 40);
            bw.Write(40); bw.Write(w); bw.Write(h); bw.Write((ushort)1); bw.Write((ushort)32);
            bw.Write(0); bw.Write(size); bw.Write(2835); bw.Write(2835); bw.Write(0); bw.Write(0);
            for (int y = h - 1; y >= 0; y--)
                for (int x = 0; x < w; x++) { Color c = b.GetPixel(x, y); bw.Write(c.B); bw.Write(c.G); bw.Write(c.R); bw.Write(c.A); }
        }
    }
    static void SaveBmp24(Bitmap b, string path) {
        int w = b.Width, h = b.Height, stride = (w * 3 + 3) & ~3, size = stride * h;
        using (var fs = new FileStream(path, FileMode.Create))
        using (var bw = new BinaryWriter(fs)) {
            bw.Write((ushort)0x4D42); bw.Write(14 + 40 + size); bw.Write(0); bw.Write(14 + 40);
            bw.Write(40); bw.Write(w); bw.Write(h); bw.Write((ushort)1); bw.Write((ushort)24);
            bw.Write(0); bw.Write(size); bw.Write(2835); bw.Write(2835); bw.Write(0); bw.Write(0);
            for (int y = h - 1; y >= 0; y--) {
                for (int x = 0; x < w; x++) { Color c = b.GetPixel(x, y); bw.Write(c.B); bw.Write(c.G); bw.Write(c.R); }
                for (int p = w * 3; p < stride; p++) bw.Write((byte)0);
            }
        }
    }
}
'@

[TbArt]::Run($dstColor, $dstSmall, $Preview)
Write-Host "書き出しました: $dstColor / $dstSmall"
