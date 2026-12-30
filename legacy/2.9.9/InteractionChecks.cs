using System;
using System.Drawing;
namespace Pulse {
internal static class InteractionChecks {
    static void Expect(bool ok,string why){if(!ok)throw new Exception(why);}
    public static void Run(){
        HoverState h=new HoverState();
        Expect(h.Update(0,1,false)==0&&h.Update(249,1,false)==0,"premature card");
        Expect(h.Update(250,1,false)==1,"first hover");
        Expect(h.Update(251,2,false)==2&&h.Update(252,3,false)==3,"change in place");
        Expect(h.Update(253,0,false)==3&&h.Update(367,0,true)==3&&h.Update(920,0,true)==3,"stay on content");
        Expect(h.Update(1000,0,false)==3&&h.Update(1119,0,false)==3&&h.Update(1120,0,false)==0,"leave delay");
        Expect(h.Update(1349,1,false)==1,"warm return");
        h.Update(1400,0,false);Expect(h.Update(1750,2,false)==0,"cold after window");
        h.Reset();h.Update(1800,1,false);h.Update(1920,2,false);Expect(h.Update(2100,2,false)==0&&h.Update(2170,2,false)==2,"track intended item");
        h.Reset();h.Update(3000,1,false);h.Update(3040,0,false);Expect(!h.Tracking&&h.Update(4050,0,false)==0,"fast pass");
        h.Reset();Expect(h.Update(4100,4,false,true)==4&&h.Update(4101,4,false,true)==4,"click shows just one card");
        Expect(h.Update(4102,0,true)==4&&h.Update(4900,0,true)==4,"clicked card not held");
        h.Update(5000,0,false);Expect(h.Update(5120,0,false)==0,"clicked card stuck open");
        foreach(int side in new[]{-1,1})foreach(int pitch in new[]{8,14,26,28}){
            var strip=new Rectangle(200-2*pitch,184,pitch*4,32);
            var icon=new Rectangle(200-pitch,184,pitch,32);
            var card=new Rectangle(36,side<0?76:224,328,100);
            var origin=new Point(200-pitch/2,200);
            h.Reset();
            Expect(h.Track(0,origin,strip,pitch,icon,card,2)==2,"click without previous hover");
            for(int i=1;i<=26;i++){
                var pt=new Point(origin.X+i*2,200+i*side);
                Expect(h.Track(32*i,pt,strip,pitch,icon,card)==2,"slow diagonal, side "+side+" pitch "+pitch+" step "+i);
            }
            var next=new Point(200+pitch/2,200);
            Expect(h.Track(900,next,strip,pitch,icon,card)==3,"horizontal switch");
            Expect(h.Track(901,origin,strip,pitch,icon,card,2)==2,"explicit switch");
            next.Y+=side*5;
            Expect(h.Track(902,next,strip,pitch,icon,card)==2&&h.Track(1000,next,strip,pitch,icon,card)==3,"settle over neighbour");
        }
        // Travelling from the lower half through a neighbour toward Expand
        // must not replace speed and usage with quota and context.
        foreach(int side in new[]{-1,1})for(int i=1;i<=4;i++){
            int x=222+(i-1)*26;
            var strip=new Rectangle(212,484,98,32);
            var slot=new Rectangle(x-13,484,26,32);
            var card=new Rectangle(x-164,side<0?176:524,328,300);
            h.Reset();
            var origin=new Point(x,500-side*8);
            Expect(h.Track(0,origin,strip,26,slot,card,i)==i,"diagonal start");
            for(int j=0;j<=5;j++){
                var pt=new Point(x+40+j*10,500+side*j*12);
                Expect(h.Track(16*(j+1),pt,strip,26,slot,card)==i,"crossing adjacent icons switched card "+i);
            }
        }
        int count=0;
        foreach(double dpi in new double[]{1,1.25,1.5,2,2.5,3})foreach(int x in new[]{12,424,1100})foreach(int y in new[]{38,190,736}){
            var area=new Rectangle(-1920,50,(int)(1240*dpi),(int)(800*dpi));
            foreach(int pitch in new[]{8,14,26,28}){
                var strip=new Rectangle(area.Left+12,100,(int)Math.Round(Math.Min(pitch*4+2,pitch*3+20)*dpi),(int)(32*dpi));
                for(int index=1;index<=4;index++){
                    var at=new Point(strip.Left+(int)Math.Round(strip.Width*.5+(index-2.5)*pitch*dpi),strip.Top+3);
                    Expect(HoverState.ChipAt(at,strip,pitch*dpi)==index,"scaled chip hit");
                    Expect(HoverState.Clicked(index,index,at,at,dpi)&&!HoverState.Clicked(index,0,at,at,dpi),"click release");
                    Expect(!HoverState.Clicked(index,index,at,new Point(at.X+(int)(4*dpi),at.Y),dpi),"drag became click");
                }
                Expect(HoverState.ChipAt(new Point(strip.Right,strip.Top),strip,pitch*dpi)==0,"outside strip");
            }
            var slot=new Rectangle(area.Left+(int)(x*dpi),area.Top+(int)(y*dpi),(int)(76*dpi),(int)(32*dpi));
            var card=HoverState.Place(slot,area,(int)(320*dpi),(int)(292*dpi),dpi);
            Expect(area.Contains(card)&&!card.IntersectsWith(slot),"bounded on monitor");
            int midX=slot.X+slot.Width/2, midY=card.Top<slot.Top?(slot.Top+card.Bottom)/2:(card.Top+slot.Bottom)/2;
            Expect(HoverState.Within(new Point(midX,midY),slot,card)&&!HoverState.Within(new Point(area.Left,midY),slot,card),"gap");
            foreach(int target in new[]{card.Left+24,card.Right-24}){
                int a=card.Top<slot.Top?slot.Top:slot.Bottom,b=card.Top<slot.Top?card.Bottom:card.Top;
                for(int j=1;j<Math.Abs(b-a);j++){
                    var pt=new Point(midX+(target-midX)*j/Math.Abs(b-a),a+Math.Sign(b-a)*j);
                    Expect(HoverState.Within(pt,slot,card),"diagonal bridge to expand");
                }
            }
            count++;
        }
        Console.WriteLine("PASS | hover delay / quick pass / switch / leave / card hold / warm return / "+count+" scaled layouts and bridges / fast and slow diagonals");
    }
#if HOVER_ONLY
    static void Main(){Run();}
#endif
}
}
