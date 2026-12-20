using System;
using System.IO;
using System.Drawing;
using System.Drawing.Imaging;
using System.Windows.Forms;
using System.Runtime.InteropServices;
using System.Threading.Tasks;

class Viewer : Form {
    [DllImport("user32")] static extern bool SetProcessDPIAware();
    [DllImport("lw_gpu.dll")] static extern int reconstruct(int w,int h,byte[] low,[Out] byte[] dst,int mode);
    Bitmap[] frames;
    string scores;
    int split=50;
    ComboBox mode=new ComboBox{DropDownStyle=ComboBoxStyle.DropDownList,Width=175};
    Label status=new Label{Dock=DockStyle.Bottom,Height=42,TextAlign=ContentAlignment.MiddleCenter};
    FlowLayoutPanel bar=new FlowLayoutPanel{Dock=DockStyle.Top,Height=56,Padding=new Padding(7)};
    Button Add(string title, EventHandler action) {
        Button b=new Button{Text=title,AutoSize=true,FlatStyle=FlatStyle.Flat,BackColor=Color.FromArgb(36,58,78)};
        b.Click+=action; bar.Controls.Add(b); return b;
    }
    Viewer() {
        Text="LumaWeave   /   织光     0.1   ·   单帧画质实验";
        Font=new Font("Microsoft YaHei UI",10);
        DoubleBuffered=true; ResizeRedraw=true;
        BackColor=Color.FromArgb(14,22,32); ForeColor=Color.WhiteSmoke;
        Size=new Size(1160,760); MinimumSize=new Size(900,530);
        Controls.Add(bar); Controls.Add(status);
        Add("打开截图",async delegate {
            using(var d=new OpenFileDialog{Filter="截图|*.png;*.jpg;*.jpeg;*.bmp",RestoreDirectory=true})
                if(d.ShowDialog()==DialogResult.OK) await LoadFrame(d.FileName);
        });
        Add("5 秒后截取鼠标所在屏",async delegate { await LoadFrame(null); });
        mode.Items.AddRange(new object[]{"原图  |  织光","原图  |  双线性","双线性  |  织光"});
        mode.SelectedIndex=0; mode.SelectedIndexChanged+=delegate{Invalidate();}; bar.Controls.Add(mode);
        Add("保存织光 PNG",delegate {
            if(frames==null)return;
            using(var d=new SaveFileDialog{Filter="PNG|*.png",FileName="LumaWeave.png",RestoreDirectory=true})
                if(d.ShowDialog()==DialogResult.OK)try{frames[2].Save(d.FileName,ImageFormat.Png);}
                catch(Exception e){MessageBox.Show(e.Message);}
        });
        MouseMove+=delegate(object s,MouseEventArgs e) {
            if(e.Button==MouseButtons.Left && frames!=null) {
                Rectangle r=Area();
                split=Math.Max(0,Math.Min(100,(e.X-r.Left)*100/r.Width)); Invalidate();
            }
        };
        status.Text="请使用 SDR 窗口或无边框模式。截屏将包含该显示器上的所有可见内容。";
    }
    async Task LoadFrame(string path) {
        bar.Enabled=false;
        try {
            Bitmap b;
            if(path==null) {
                Hide(); await Task.Delay(5000);
                if(IsDisposed)return;
                Rectangle r=Screen.FromPoint(Cursor.Position).Bounds;
                b=new Bitmap(r.Width,r.Height);
                using(Graphics g=Graphics.FromImage(b))g.CopyFromScreen(r.Location,Point.Empty,r.Size);
                Show(); Activate();
            } else b=new Bitmap(path);
            status.Text="正在计算…";
            using(b) await Task.Run(()=>ProcessFrame(b));
            status.Text=scores; Invalidate();
        } catch(Exception e) { Show();status.Text="无法处理画面："+e.Message; }
        finally { bar.Enabled=true; }
    }
    static byte[] Pixels(Bitmap b,byte[] data) {
        var rect=new Rectangle(0,0,b.Width,b.Height);
        var bits=b.LockBits(rect,data==null?ImageLockMode.ReadOnly:ImageLockMode.WriteOnly,PixelFormat.Format32bppArgb);
        try {
            if(data==null) {
                data=new byte[b.Width*b.Height*4];
                Marshal.Copy(bits.Scan0,data,0,data.Length);
            } else Marshal.Copy(data,0,bits.Scan0,data.Length);
            return data;
        } finally {b.UnlockBits(bits);}
    }
    void ProcessFrame(Bitmap b) {
        int w=b.Width&~1,h=b.Height&~1;
        if(w<2||h<2||w>8192||h>8192)throw new Exception("尺寸须在 2 至 8192 之间");
        var next=new Bitmap[3];
        next[0]=new Bitmap(w,h);
        using(Graphics g=Graphics.FromImage(next[0]))g.DrawImageUnscaled(b,0,0);
        byte[] src=Pixels(next[0],null),low=new byte[w*h],dst=new byte[src.Length];
        for(int y=0;y<h;y+=2)for(int x=0;x<w;x+=2) {
            int i=4*(y*w+x);
            for(int c=0;c<3;c++,i++)low[y*w+2*x+c]=(byte)((src[i]+src[i+4]+src[i+4*w]+src[i+4*w+4]+2)/4);
        }
        string label=String.Format("{0}×{1} → {2}×{3}    ",w/2,h/2,w,h);
        for(int m=0;m<2;m++) {
            if(reconstruct(w,h,low,dst,m)!=0)throw new Exception("检查 DX12 支持及程序目录内的 DXIL 文件");
            next[m+1]=new Bitmap(w,h);Pixels(next[m+1],dst);
            long sum=0;
            for(int i=0;i<src.Length;i++)if(i%4!=3){int d=src[i]-dst[i];sum+=d*d;}
            label+=(m==0?"双线性 ":"织光 ")+(sum==0?"∞":(10*Math.Log10(65025.0*3*w*h/sum)).ToString("F2"))+" dB     ";
        }
        lock(this) {
            if(frames!=null)foreach(var old in frames)old.Dispose();
            frames=next;scores=label+"拖动分界线 · RGB PSNR";
        }
    }
    Rectangle Area() {
        float scale=Math.Min((float)ClientSize.Width/frames[0].Width,(float)(ClientSize.Height-bar.Height-status.Height)/frames[0].Height);
        int w=Math.Max(1,(int)(frames[0].Width*scale)),h=Math.Max(1,(int)(frames[0].Height*scale));
        return new Rectangle((ClientSize.Width-w)/2,bar.Height+(ClientSize.Height-bar.Height-status.Height-h)/2,w,h);
    }
    protected override void OnPaint(PaintEventArgs e) {
        lock(this) {
            Graphics g=e.Graphics;
            if(frames==null) {
                TextRenderer.DrawText(g,"打开游戏截图，或点击截屏后切回游戏",Font,ClientRectangle,Color.LightCyan,TextFormatFlags.HorizontalCenter|TextFormatFlags.VerticalCenter);
                return;
            }
            Rectangle r=Area();int x=r.Left+r.Width*split/100;
            g.DrawImage(frames[mode.SelectedIndex==2?1:0],r);
            var state=g.Save();g.SetClip(new Rectangle(x,r.Top,r.Right-x,r.Height));
            g.DrawImage(frames[mode.SelectedIndex==1?1:2],r);g.Restore(state);
            g.DrawLine(Pens.Aquamarine,x,r.Top,x,r.Bottom);
        }
    }
    [STAThread] static int Main(string[] args) {
        SetProcessDPIAware();Application.EnableVisualStyles();
        Directory.SetCurrentDirectory(AppDomain.CurrentDomain.BaseDirectory);
        using(var v=new Viewer()) {
            if(args.Length==0){Application.Run(v);return 0;}
            try {
                using(var b=new Bitmap(323,185)) {
                    using(var g=Graphics.FromImage(b)){g.Clear(Color.Teal);g.FillRectangle(Brushes.Orange,53,12,93,115);}
                    v.ProcessFrame(b);
                    if(v.frames[2].GetPixel(75,60).ToArgb()!=Color.Orange.ToArgb() || v.frames[1].Width!=322)return 2;
                    using(var canvas=new Bitmap(v.Width,v.Height))v.DrawToBitmap(canvas,v.ClientRectangle);
                }
                return 0;
            } catch {return 1;}
        }
    }
}
