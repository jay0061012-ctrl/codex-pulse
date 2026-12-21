using System;
using System.Drawing;

namespace Pulse {
// Pure timing and placement logic. No dependency on HWNDs, menus or mouse simulation.
internal sealed class HoverState {
    internal const int OpenDelay=250, LeaveDelay=120, WarmDelay=350;
    int waiting;
    long due=-1,close=-1,warm=-1;
    public int Active {get; private set;}
    public bool Tracking {get{return Active>0||waiting>0;}}
    public static int ChipAt(Point pt,Rectangle strip,double stride){
        if(stride<=0||!strip.Contains(pt))return 0;
        double origin=strip.Left+strip.Width*.5-stride*2;
        return 1+Math.Max(0,Math.Min(3,(int)Math.Floor((pt.X-origin)/stride)));
    }
    public static bool Clicked(int start,int end,Point down,Point up,double dpi){
        return start>0&&start==end&&Math.Abs(down.X-up.X)+Math.Abs(down.Y-up.Y)<4*dpi;
    }
    public void Reset(){Active=waiting=0;due=close=warm=-1;}
    public int Update(long now,int item,bool onCard){
        if(Active>0&&close>=0&&now>=close){Active=0;close=-1;}
        if(item>0){
            close=-1;
            if(Active>0||now<warm){
                waiting=0;Active=item;warm=-1;
            }else if(waiting!=item){
                waiting=item;due=now+OpenDelay;
            }else if(now>=due){
                Active=item;waiting=0;warm=-1;
            }
        }else{
            waiting=0;
            if(Active>0){
                if(onCard){close=warm=-1;}
                else if(close<0){close=now+LeaveDelay;warm=now+WarmDelay;}
            }
        }
        return Active;
    }
    public static Rectangle Place(Rectangle slot, Rectangle area,int width,int height,double dpi){
        int inset=(int)Math.Round(12*dpi),gap=(int)Math.Round(8*dpi);
        area.Inflate(-inset,-inset);
        width=Math.Min(width,area.Width);
        int above=slot.Top-area.Top-gap,below=area.Bottom-slot.Bottom-gap;
        bool up=height<=above||above>=below;
        height=Math.Max(1,Math.Min(height,up?above:below));
        int x=Math.Min(area.Right-width,Math.Max(area.Left,slot.Left+(slot.Width-width)/2));
        return new Rectangle(x,up?slot.Top-gap-height:slot.Bottom+gap,width,height);
    }
    // A narrow gap between the card and the source stays traversable even with slow mouse travel.
    public static bool Within(Point cursor,Rectangle slot,Rectangle card){
        if(card.IsEmpty)return false;
        if(card.Contains(cursor))return true;
        int a=card.Bottom<=slot.Top?card.Bottom:slot.Bottom;
        int b=card.Bottom<=slot.Top?slot.Top:card.Top;
        return cursor.Y>=a&&cursor.Y<b&&cursor.X>=Math.Max(slot.Left,card.Left)&&cursor.X<Math.Min(slot.Right,card.Right);
    }
}
}
