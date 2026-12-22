// A window of one colour with its name on it, and how often it was painted: enough to tell in a screenshot which
// app is where, and whether what shows is the window or a picture of it.
using System;
using System.Drawing;
using System.Windows.Forms;

class LabForm : Form
{
    int paints;
    readonly Button minimize = new Button { Text = "app minimize", Size = new Size(130, 32), Location = new Point(16, 16), BackColor = Color.White };

    LabForm(string[] a)
    {
        Text = "Lab $NAME$";
        BackColor = ColorTranslator.FromHtml("$COLOR$");
        DoubleBuffered = true;
        StartPosition = FormStartPosition.Manual;
        Location = new Point(int.Parse(a[0]), int.Parse(a[1]));
        Size = new Size(int.Parse(a[2]), int.Parse(a[3]));
        if (a.Length > 4 && a[4] == "maximized") WindowState = FormWindowState.Maximized;
        minimize.Click += delegate { WindowState = FormWindowState.Minimized; };
        Controls.Add(minimize);
        Resize += delegate { Invalidate(); };
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        base.OnPaint(e);
        ++paints;
        using (var f = new Font("Segoe UI", 34, FontStyle.Bold))
            e.Graphics.DrawString("$NAME$", f, Brushes.White, 20, 70);
        for (int x = 0; x < ClientSize.Width; x += 40)
            e.Graphics.DrawLine(Pens.White, x, ClientSize.Height - 20, x + 20, ClientSize.Height - 4);
    }

    [STAThread]
    static void Main(string[] a)
    {
        SetProcessDPIAware();
        Application.EnableVisualStyles();
        Application.Run(new LabForm(a.Length >= 4 ? a : new[] { "200", "120", "600", "400" }));
    }

    [System.Runtime.InteropServices.DllImport("user32.dll")]
    static extern bool SetProcessDPIAware();
}
