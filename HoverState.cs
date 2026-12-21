using System;
using System.Drawing;

namespace Pulse {
// Pure timing and placement logic. No dependency on HWNDs, menus or mouse simulation.
internal sealed class HoverState {
    internal const int OpenDelay=250, LeaveDelay=120, WarmDelay=350;
    int waiting;
    long due=-1,close=-1,warm=-1;
    Point previous,clickAt;
    int clickedChip;
    long towardsUntil=-1;
    public int Active {get; private set;}
    public bool Tracking {get{return Active>0||waiting>0;}}
    public static int ChipAt(Point pt,Rectangle strip,double stride){
        if(stride<=0||!strip.Contains(pt))return 0;
        double origin=strip.Left+strip.Width*.5-stride*2;
        return 1+Math.Max(0,Math.Min(3,(int)Math.Floor((pt.X-origin)/stride)));
    }
    public static bool Clicked(int start,int end,Point down,Point up,double dpi){
        return start>0&&start==end&&Math.Abs(down.X-up.X)<4*dpi&&Math.Abs(down.Y-up.Y)<4*dpi;
    }
    public void Reset(){Active=waiting=clickedChip=0;due=close=warm=towardsUntil=-1;previous=Point.Empty;}
    public int Track(long now,Point pt,Rectangle strip,double stride,Rectangle slot,Rectangle card,int click=0){
        int chip=ChipAt(pt,strip,stride);
        // Do not reinterpret the same stationary pointer as hovering another
        // icon after a layout change. Normal tracking resumes on movement.
        if(click!=0){clickedChip=click;clickAt=pt;}
        else if(pt!=clickAt||!Rectangle.Inflate(strip,2*strip.Height,strip.Height/2).Contains(pt))clickedChip=0;
        if(clickedChip!=0)chip=clickedChip;
        // The pointer may cross another icon on the way to a footer button.
        // Only defer a switch while travelling toward the open card. A click
        // or a horizontal sweep through the centres still switches at once.
        if(click==0&&Active!=0&&chip!=0&&!card.IsEmpty&&strip.Contains(previous)){
            bool above=card.Bottom<=slot.Top;
            int direction=above?previous.Y-pt.Y:pt.Y-previous.Y;
            if(direction<0)towardsUntil=-1;
            else if(direction>0)towardsUntil=now+90;
            if(now<towardsUntil)chip=Active;
        }else towardsUntil=-1;
        previous=pt;
        return Update(now,chip,Active>0&&Within(pt,slot,card),click!=0);
    }
    public int Update(long now,int item,bool onCard,bool clicked=false){
        if(Active>0&&close>=0&&now>=close){Active=0;close=-1;}
        if(item>0){
            close=-1;
            if(clicked||Active>0||now<warm){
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
    // Widen the bridge towards the card so a diagonal path to either
    // footer button is safe even at the narrowest icon spacing.
    public static bool Within(Point cursor,Rectangle slot,Rectangle card){
        if(card.IsEmpty)return false;
        if(card.Contains(cursor))return true;
        bool above=card.Bottom<=slot.Top;
        int middle=slot.Top+slot.Height/2;
        int a=above?card.Bottom:middle,b=above?middle:card.Top;
        if(cursor.Y<a||cursor.Y>=b)return false;
        double t=(above?b-cursor.Y:cursor.Y-a+1)/(double)(b-a);
        return cursor.X>=slot.Left+(card.Left-slot.Left)*t&&cursor.X<slot.Right+(card.Right-slot.Right)*t;
    }
}
}
