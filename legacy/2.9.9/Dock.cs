using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using System.IO;
namespace Pulse {
// Read only the desktop usage switch. The host can rewrite its configuration while we sample it.
internal sealed class ContextOption {
    readonly string file;
    long stamp=-1;
    bool? last;
    public ContextOption(string home){file=Path.Combine(home,"config.toml");}
    internal static bool? Parse(TextReader input) {
        string line;bool desktop=false;
        while((line=input.ReadLine())!=null){
            int hash=line.IndexOf('#');if(hash>=0)line=line.Substring(0,hash);
            line=line.Trim();
            if(line.StartsWith("[")){desktop=line=="[desktop]";continue;}
            int eq=line.IndexOf('=');
            if(eq<0)continue;
            string key=line.Substring(0,eq).Trim();
            if((desktop&&key=="show-context-window-usage")||key=="desktop.show-context-window-usage"){
                bool b;if(bool.TryParse(line.Substring(eq+1).Trim(),out b))return b;
            }
        }
        return null;
    }
    public bool? Read(){
        try{
            long t=File.GetLastWriteTimeUtc(file).Ticks;
            if(stamp!=t){
                using(var f=new FileStream(file,FileMode.Open,FileAccess.Read,FileShare.ReadWrite|FileShare.Delete))
                using(var r=new StreamReader(f)){
                    if(f.Length==0)return last;
                    var value=Parse(r);
                    if(File.GetLastWriteTimeUtc(file).Ticks==t){last=value;stamp=t;}
                }
            }
        }catch(IOException){}catch(UnauthorizedAccessException){}
        return last;
    }
}
// Passive alignment: look for the lower edge and '+' shape in a narrow band.
// No accessibility tree, text extraction, captured files or input to the host.
internal partial class Dock {
    int w,h;
    int[] pixels;
    public int Left,Right,Center,Picker;
    public bool NativeRing;
    public bool? ShowUsage;
    public double Scale;
    public int ModelMid;
    public int LastIcon;
    public int ComposerRight;
    int composerShade=-1;
    public int MeasuredLeft,MeasuredRight;
    internal static bool PopupSize(int width,int height,double dpi){
        return width>=10*dpi&&height>=4*dpi&&height<=200*dpi&&width<=960*dpi;
    }
    internal bool UnsafeAfterLayout(Dock old,double dpi){
        if(MeasuredRight<=MeasuredLeft||old.Picker<=0)return false;
        if(Math.Abs(MeasuredRight-old.ComposerRight)>8*dpi||
            Math.Abs(MeasuredLeft-old.Left)>8*dpi)return true;
        int pitch=Math.Max(16,Math.Min(26,(old.Available(dpi)-2)/4));
        return old.LastIcon-(3.5*pitch+1)*dpi<MeasuredLeft-1||
            old.LastIcon+14*dpi>MeasuredRight-70*dpi;
    }
    // A wide candidate window can cover the picker AND the baseline sampled
    // by Covered(). Use the last clear frame to check the flat lower padding.
    // Require part of the old surface as well as a wide contrasting block.
    bool SplitBackground(Dock old,int ox,int oy){
        if(old.composerShade<0||old.Scale<=0)return false;
        double s=old.Scale;
        int y=old.ModelMid-oy+(int)Math.Round(15*s);
        int first=Math.Max(0,old.Left-ox-(int)Math.Round(92*s));
        int end=Math.Min(w,old.ComposerRight-ox-(int)Math.Round(20*s));
        int step=Math.Max(1,(int)Math.Round(s)),plain=0,contrast=0;
        bool surface=false,popup=false;
        if(y<0||y>=h)return false;
        for(int x=first;x<end;x+=step){
            int delta=Math.Abs(At(x,y)-old.composerShade);
            plain=delta<=8?plain+step:0;
            contrast=delta>48?contrast+step:0;
            if(plain>=16*s)surface=true;
            if(contrast>=32*s)popup=true;
            if(surface&&popup)return true;
        }
        return false;
    }
    public bool Obscured;
    // A candidate panel may be painted by the host itself. Its flat, wide
    // background must never be treated as the left edge of the model text.
    internal bool Covered(int picker,int mid,double scale){
        int reach=(int)Math.Round(96*scale),span=(int)Math.Round(45*scale);
        int baseline=At(picker,mid+(int)Math.Round(14*scale));
        if(baseline<0)return false;
        for(int dy=-8;dy<=6;dy+=2){
            int y=mid+(int)Math.Round(dy*scale),run=0;
            for(int x=picker-reach;x<picker+span;x+=2){
                int value=At(x,y);
                if(value>=0&&Math.Abs(value-baseline)>48){
                    run+=2;if(run>=24*scale)return true;
                }else run=0;
            }
        }
        return false;
    }
    internal void CopyGeometry(Dock source){
        Left=source.Left;Right=source.Right;Center=source.Center;Picker=source.Picker;
        NativeRing=source.NativeRing;Scale=source.Scale;ModelMid=source.ModelMid;
        LastIcon=source.LastIcon;ComposerRight=source.ComposerRight;composerShade=source.composerShade;
    }
    int previousPicker=-1;
    public int Available(double dpi){
        if(Picker==0)return (int)((Right-Left)/dpi);
        // Distance from the last icon centre to the first hit target is 3.5 spacings plus a 1 DIP margin.
        int pitch=(int)Math.Floor(((LastIcon-Left)/dpi-1)/3.5);
        return 4*Math.Max(8,Math.Min(26,pitch))+2;
    }
    public int StripX(int width,int pitch,double dpi) {
        if(Picker==0)return Right-width;
        return (int)Math.Round(LastIcon-width*.5-1.5*pitch*dpi);
    }
    // Bridge a missing automation frame while a window is being dragged or
    // moved between screens. Keep the strip inside the new host's bounds.
    public void Reframe(Rectangle from,Rectangle to,double scaleRatio){
        if(from.Width<=0||from.Height<=0||to.Width<=0||to.Height<=0)return;
        int x=to.Left+(int)Math.Round((Picker-from.Left)*(double)to.Width/from.Width);
        int y=to.Bottom-(int)Math.Round((from.Bottom-ModelMid)*scaleRatio);
        x=Math.Min(to.Right-1,Math.Max(to.Left+1,x));
        y=Math.Min(to.Bottom-1,Math.Max(to.Top+1,y));
        Left=x+(int)Math.Round((Left-Picker)*scaleRatio);
        Right=x+(int)Math.Round((Right-Picker)*scaleRatio);
        LastIcon=x+(int)Math.Round((LastIcon-Picker)*scaleRatio);
        ComposerRight=x+(int)Math.Round((ComposerRight-Picker)*scaleRatio);
        Center=y+(int)Math.Round((Center-ModelMid)*scaleRatio);
        Picker=x;ModelMid=y;Scale*=scaleRatio;
    }
    internal static int LastCenter(int modelLeft,double scale,bool native){
        // The host places its 12 DIP ring 21 DIP before the label. Reserve exactly one more slot when visible.
        return modelLeft-(int)Math.Round((native?47:21)*scale,MidpointRounding.AwayFromZero);
    }
    public void Reset(){previousPicker=-1;Picker=LastIcon=ModelMid=0;NativeRing=false;composerShade=-1;}
    static int L(int bgr){return ((bgr&255)+((bgr>>8)&255)*2+((bgr>>16)&255))/4;}
    static bool neutral(int v){
        int g=(v>>8)&255;
        return Math.Abs(g-(v&255))<13&&Math.Abs(g-((v>>16)&255))<13;
    }
    int At(int x,int y){
        if(x<0||x>=w||y<0||y>=h)return -1;
        return L(pixels[y*w+x]);
    }
    bool HasCross(int x,int y,double s,int baseColor) {
        int a=(int)Math.Round(4.2*s),b=(int)Math.Round(3.3*s),edge=(int)Math.Round(7.7*s);
        int delta=baseColor<125?1:-1;
        if((At(x,y)-baseColor)*delta<76||(At(x-a,y)-baseColor)*delta<48||(At(x+a,y)-baseColor)*delta<48||
           (At(x,y-a)-baseColor)*delta<48||(At(x,y+a)-baseColor)*delta<48)return false;
        foreach(int i in new[]{1,-1}){
            if(Math.Abs(At(x+i*b,y-b)-baseColor)>10||Math.Abs(At(x+i*b,y+b)-baseColor)>10||
               Math.Abs(At(x+i*edge,y)-baseColor)>26||Math.Abs(At(x,y+i*edge)-baseColor)>26)return false;
        }
        return true;
    }
    // Use only contrast and spacing of the control group, independent of model name and language.
    internal int PickerEdge(int right,int safeLeft,int y,int shade,double s){
        int stop=Math.Max(safeLeft,(int)(right-355*s));
        int hi=y-(int)(4*s),lo=y+(int)(5*s);
        int first=0,last=0,hits=0,shortLabel=0;
        for(int x=right-(int)(78*s);x>=stop;x--){
            if(last>0&&last-x>9*s){
                if(first-last>=32*s&&hits>8*s)return last;
                if(shortLabel==0&&first-last>=14*s&&hits>4*s)shortLabel=last;
                first=last=hits=0;
            }
            int count=0;
            for(int j=hi;j<=lo;j++){
                if(j<0||j>=h||x<0||x>=w)continue;
                int color=pixels[j*w+x];
                if(neutral(color)&&Math.Abs(L(color)-shade)>114)count++;
            }
            if(count<Math.Max(1,(int)(s*.55)))continue;
            if(first==0)first=x;
            last=x;hits++;
        }
        return first-last>=32*s&&hits>8*s?last:shortLabel;
    }
    internal int RingCenter(int picker,int y,int shade,double s){
        // Only test the left arc. The right side can momentarily overlap our own last icon.
        int best=0,bestScore=0;
        for(int dx=(int)Math.Round(18*s);dx<=Math.Round(25*s);dx++){
            int cx=picker-dx;
            for(int cy=y-(int)Math.Ceiling(s);cy<=y+Math.Ceiling(s);cy++){
                int score=0;
                for(int j=-4;j<=4;j++){
                    double t=j*.24;
                    int ax=cx-(int)Math.Round(5*s*Math.Cos(t)),ay=cy+(int)Math.Round(5*s*Math.Sin(t));
                    int ox=cx-(int)Math.Round(7.5*s*Math.Cos(t)),oy=cy+(int)Math.Round(7.5*s*Math.Sin(t));
                    int inside=At(cx-(int)Math.Round(2.6*s*Math.Cos(t)),cy+(int)Math.Round(2.6*s*Math.Sin(t)));
                    int arc=At(ax,ay);
                    if(arc<0||Math.Abs(At(ox,oy)-shade)>7||Math.Abs(arc-shade)<9)continue;
                    score+=2;
                    if(Math.Abs(inside-shade)<7)score++;
                    if(Math.Abs(arc-shade)<45)score++;
                }
                if(score>bestScore){best=cx;bestScore=score;}
            }
        }
        return bestScore>=22?best:0;
    }
    // Use the painted cap height of the model name, rather than the lower-left plus or the editor frame.
    internal int ModelLine(int x,int y,int shade,double s) {
        int radius=(int)Math.Ceiling(9*s),lo=h,hi=-1;
        int stop=Math.Min(w,x+(int)Math.Round(60*s));
        for(int j=Math.Max(0,y-radius);j<=Math.Min(h-1,y+radius);j++){
            int n=0;
            for(int i=x;i<stop;i++){
                int v=pixels[j*w+i];
                if(neutral(v)&&Math.Abs(L(v)-shade)>110)n++;
            }
            if(n<Math.Max(2,(int)Math.Round(1.5*s)))continue;
            lo=Math.Min(lo,j);hi=j;
        }
        if(hi-lo+1<6*s||hi-lo+1>15*s)return y+(int)Math.Round(s);
        return (lo+hi+1)/2;
    }
    bool Find(double dpi) {
        int min=(int)(242*dpi);
        for(int y=h-2;y>30*dpi;y--){
            int row=y*w;
            for(int x=0;x<w-min;) {
                int pixel=pixels[row+x],shade=L(pixel);
                if(!((shade>=31&&shade<=92)||shade>=216)||!neutral(pixel)){x+=Math.Max(1,(int)dpi);continue;}
                int a=x++;
                while(x<w&&pixels[row+x]==pixel)x++;
                int b=x;
                if(b-a<min||b-a>1150*dpi||a<1||b>=w)continue;
                int mid=(a+b)/2;
                if(Math.Abs(At(mid,y-2)-shade)>3)continue;
                // The last straight part of the bottom curve is directly below the plus and send controls.
                bool under=false;
                for(int t=1;t<=Math.Ceiling(3.5*dpi);t++){
                    if(y+t>=h)break;
                    if(Math.Abs(At(mid,y+t)-shade)>8&&Math.Abs(At(mid-(int)(32*dpi),y+t)-shade)>8){under=true;break;}
                }
                if(!under)continue;
                int edge=y;
                for(int t=y;t<h&&t<y+6*dpi;t++){
                    int v=At(mid,t);
                    if(Math.Abs(v-shade)<=4)edge=t;else break;
                }
                int y0=edge-(int)Math.Round(20.6*dpi);
                for(int k=0;k<=Math.Ceiling(7*dpi);k++){
                    for(int sign=1;sign>=-1;sign-=2){
                        int cy=y0+k*sign;
                        double s=(edge-cy)/21.2;
                        if(s<dpi*.72||s>dpi*1.29)continue;
                        int start=Math.Max(0,a-(int)(6*dpi)),end=Math.Min(w,a+(int)(16*dpi));
                        for(int cx=start;cx<end;cx++){
                            if(!HasCross(cx,cy,s,shade))continue;
                            int x0=cx,x1=cx,y1=cy,y2=cy;
                            while(x0>0&&x0>cx-10*dpi&&Math.Abs(At(x0-1,cy)-shade)>50)x0--;
                            while(x1<w-1&&x1<cx+10*dpi&&Math.Abs(At(x1+1,cy)-shade)>50)x1++;
                            while(y1>0&&y1>cy-10*dpi&&Math.Abs(At(cx,y1-1)-shade)>50)y1--;
                            while(y2<h-1&&y2<cy+10*dpi&&Math.Abs(At(cx,y2+1)-shade)>50)y2++;
                            double actual=(x1-x0+y2-y1+2)/24.0;
                            if(actual<s*.80||actual>s*1.25)continue;
                            int plus=(x0+x1+1)/2;Center=(y1+y2+1)/2;
                            double scale=(edge-Center)/21.2;
                            if(Math.Abs(scale-dpi)<.075*dpi)scale=dpi;
                            Scale=scale;
                            int right=a+b-plus+(int)Math.Round(22*scale);
                            int left=plus-(int)Math.Round(22*scale);
                            if(left<-2||right>w+2||right-left<300*scale)continue;
                            // Exclude the access picker on the left, model / context / microphone / send on the right.
                            int safeLeft=plus+(int)Math.Round(92*scale);
                            MeasuredLeft=safeLeft;MeasuredRight=right;
                            int picker=PickerEdge(right,safeLeft,Center,shade,scale);
                            // Never guess a point from the edge of the window or
                            // the width of another chat's selector.
                            if(picker<=0)continue;
                            bool native=ShowUsage??(previousPicker==picker&&!NativeRing?false:RingCenter(picker,Center,shade,scale)>0);
                            int lastIcon=LastCenter(picker,scale,native);
                            int safeRight=lastIcon+(int)Math.Round(14*dpi);
                            if(lastIcon-safeLeft<28*dpi)continue;
                            Left=safeLeft;Right=safeRight;NativeRing=native;Picker=picker;ComposerRight=right;
                            previousPicker=picker;composerShade=shade;
                            LastIcon=lastIcon;
                            ModelMid=ModelLine(picker,Center,shade,scale);
                            return true;
                        }
                    }
                }
            }
        }
        return false;
    }
    public bool Match(Bitmap image,double dpi,Dock previous=null,int ox=0,int oy=0){
        MeasuredLeft=MeasuredRight=0;
        w=image.Width;h=image.Height;
        if(pixels==null||pixels.Length<w*h)pixels=new int[w*h];
        var d=image.LockBits(new Rectangle(0,0,w,h),ImageLockMode.ReadOnly,PixelFormat.Format32bppArgb);
        try{Marshal.Copy(d.Scan0,pixels,0,w*h);}
        finally{image.UnlockBits(d);}
        try{
            Obscured=false;
            bool found=Find(dpi);
            if(MeasuredRight>0){MeasuredLeft+=ox;MeasuredRight+=ox;}
            if(previous!=null&&(!found||MeasuredRight<previous.ComposerRight-8*dpi)&&
               (MeasuredRight<=MeasuredLeft||Math.Abs(MeasuredLeft-previous.Left)<=8*dpi)&&
               SplitBackground(previous,ox,oy)){
                Obscured=true;return false;
            }
            if(previous!=null&&(!found||Math.Abs(ComposerRight+ox-previous.ComposerRight)<=2)&&Covered(previous.Picker-ox,previous.ModelMid-oy,dpi)){
                Obscured=true;return false;
            }
            if(!found)return false;
            if(Covered(Picker,ModelMid,Scale)){Obscured=true;return false;}
            return true;
        }
        finally{Array.Clear(pixels,0,w*h);}
    }
    public bool Locate(int left,int top,int width,int height,double dpi,Dock previous=null){
        Obscured=false;MeasuredLeft=MeasuredRight=0;
        int band=Math.Min(height,(int)Math.Ceiling(157*dpi));
        if(width<340*dpi||band<65*dpi)return false;
        try{
            using(var b=new Bitmap(width,band,PixelFormat.Format32bppArgb)){
                using(var g=Graphics.FromImage(b))g.CopyFromScreen(left,top+height-band,0,0,b.Size,CopyPixelOperation.SourceCopy);
                if(!Match(b,dpi,previous,left,top+height-band))return false;
                Left+=left;Right+=left;ComposerRight+=left;Center+=top+height-band;ModelMid+=top+height-band;
                if(Picker>0){Picker+=left;LastIcon+=left;}
                return true;
            }
        }catch{return false;}
    }
}

// UI Automation can briefly report a control in the message area while
// rebuilding the composer. Only a second independent read may move a
// stationary window's toolbar to a substantially different row.
internal sealed class SelectorMotion {
    internal const int ConfirmMs=60;
    long since=-1;
    int x,y;
    internal void Reset(){since=-1;}
    internal bool Accept(Dock old,Dock next,bool frameChanged,double dpi,long now){
        if(old==null||frameChanged||Math.Abs(old.ModelMid-next.ModelMid)<100*dpi){
            Reset();return true;
        }
        if(since<0||now-since>300||Math.Abs(next.Picker-x)>4*dpi||Math.Abs(next.ModelMid-y)>4*dpi){
            x=next.Picker;y=next.ModelMid;since=now;return false;
        }
        if(now-since<ConfirmMs)return false;
        Reset();return true;
    }
}

// Pixel fallback. Missing, obscured or unconfirmed measurements never revoke
// a usable position. Window lifetime is handled separately by Companion.
internal sealed class DockFilter {
    readonly Dock pending=new Dock();
    int count;
    long holdUntil;
    public bool Waiting {get{return count>0;}}
    public void Clear(){count=0;holdUntil=0;}
    static bool Near(Dock a,Dock b,double dpi){
        int tolerance=(int)Math.Ceiling(1.5*dpi);
        return a.NativeRing==b.NativeRing&&Math.Abs(a.LastIcon-b.LastIcon)<=tolerance&&
            Math.Abs(a.ModelMid-b.ModelMid)<=tolerance&&Math.Abs(a.ComposerRight-b.ComposerRight)<=tolerance&&
            Math.Abs(a.Left-b.Left)<=tolerance&&Math.Abs(a.Available(dpi)-b.Available(dpi))<=4;
    }
    public bool Observe(Dock live,Dock probe,bool found,bool aligned,bool blocked,double dpi,long ms){
        blocked|=probe.Obscured;
        if(found&&!blocked&&ms>=holdUntil&&probe.MeasuredRight>probe.MeasuredLeft&&
           (!aligned||probe.UnsafeAfterLayout(live,dpi))){
            live.CopyGeometry(probe);Clear();return true;
        }
        if(found&&aligned&&Math.Abs(probe.Center-live.Center)<=1&&Math.Abs(probe.ComposerRight-live.ComposerRight)<=2)
            probe.ModelMid=live.ModelMid;
        return Update(live,found?probe:null,aligned,blocked,dpi,ms);
    }
    public bool Update(Dock live,Dock sample,bool aligned,bool blocked,double dpi,long ms){
        if(blocked){Clear();holdUntil=ms+420;return aligned;}
        if(ms<holdUntil)return aligned;
        if(sample==null){count=0;return aligned;}
        if(aligned&&Near(live,sample,dpi)){count=0;return true;}
        if(count==0||!Near(pending,sample,dpi)){pending.CopyGeometry(sample);count=1;return aligned;}
        live.CopyGeometry(sample);Clear();return true;
    }
}
}



