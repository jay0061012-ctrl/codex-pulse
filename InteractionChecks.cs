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
        int count=0;
        foreach(double dpi in new double[]{1,1.25,1.5,2,2.5,3})foreach(int x in new[]{12,424,1100})foreach(int y in new[]{38,190,736}){
            var area=new Rectangle(-1920,50,(int)(1240*dpi),(int)(800*dpi));
            var slot=new Rectangle(area.Left+(int)(x*dpi),area.Top+(int)(y*dpi),(int)(76*dpi),(int)(32*dpi));
            var card=HoverState.Place(slot,area,(int)(320*dpi),(int)(292*dpi),dpi);
            Expect(area.Contains(card)&&!card.IntersectsWith(slot),"bounded on monitor");
            int midX=slot.X+slot.Width/2, midY=card.Top<slot.Top?(slot.Top+card.Bottom)/2:(card.Top+slot.Bottom)/2;
            Expect(HoverState.Within(new Point(midX,midY),slot,card)&&!HoverState.Within(new Point(area.Left,midY),slot,card),"gap");
            count++;
        }
        Console.WriteLine("PASS | hover delay / quick pass / switch / leave / card hold / warm return / "+count+" scaled layouts and bridges");
    }
#if HOVER_ONLY
    static void Main(){Run();}
#endif
}
}
