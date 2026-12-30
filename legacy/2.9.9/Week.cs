using System;
using System.Collections.Generic;
using System.Linq;
namespace Pulse {
internal sealed class Reading {
    public long At,Reset;
    public double Used;
}
internal sealed class Week {
    const long Day=86400;
    const long Step=7*Day/100;
    public static int RemainingPercent(long seconds){
        return (int)((Math.Max(0L,Math.Min(7*Day,seconds))+Step/2)/Step);
    }
    public int Marker;
    public long Reset,Exhaust,Span;
    public double Today=-1,Rate=-1,Used;
    public bool Stale;
    public SortedDictionary<DateTime,double> Daily=new SortedDictionary<DateTime,double>();
    // The same cumulative counter is reported by multiple chats. A repeat
    // or a late, lower reading must never add a second copy of the usage.
    static SortedDictionary<DateTime,double> DailyInCycle(Reading[] points,long start){
        var days=new SortedDictionary<DateTime,double>();
        double level=points[0].At<=start+3600?0:points[0].Used;
        foreach(var p in points){
            var date=DateTimeOffset.FromUnixTimeSeconds(p.At).LocalDateTime.Date;
            double sum;days.TryGetValue(date,out sum);
            days[date]=sum+Math.Max(0,p.Used-level);
            level=Math.Max(level,p.Used);
        }
        return days;
    }
    public static DateTime FirstDay(DateTime date,bool previousWeek){
        return date.Date.AddDays(previousWeek?-7-((int)date.DayOfWeek+6)%7:-6);
    }
    // Keep both sides of a mid-day reset. Missing dates are deliberately
    // absent, so the chart can distinguish missing data from a measured 0%.
    public static Dictionary<DateTime,List<double>> Trend(IEnumerable<Reading> history,long now){
        var result=new Dictionary<DateTime,List<double>>();
        var readings=history.Where(p=>p.At<=now&&p.At<p.Reset&&p.At>=p.Reset-7*Day-60)
            .OrderBy(p=>p.Reset).ToArray();
        int first=0;
        while(first<readings.Length){
            long reset=readings[first].Reset;
            int end=first+1;
            while(end<readings.Length&&readings[end].Reset-reset<=60)end++;
            var cycle=new ArraySegment<Reading>(readings,first,end-first)
                .OrderBy(p=>p.At).ThenBy(p=>p.Used).ToArray();
            var days=DailyInCycle(cycle,reset-7*Day);
            // One late nonzero snapshot gives a baseline, not a day of zero usage.
            if(cycle[0].Used>0&&cycle[0].At>reset-7*Day+3600){
                var date=DateTimeOffset.FromUnixTimeSeconds(cycle[0].At).LocalDateTime.Date;
                if(cycle.Length==1||DateTimeOffset.FromUnixTimeSeconds(cycle[1].At).LocalDateTime.Date!=date)days.Remove(date);
            }
            foreach(var day in days){
                List<double> portions;
                if(!result.TryGetValue(day.Key,out portions))result[day.Key]=portions=new List<double>();
                portions.Add(day.Value);
            }
            first=end;
        }
        return result;
    }
    public static Week Build(IEnumerable<Reading> history,WindowLimit quota,long now){
        if(quota==null||quota.Minutes!=10080||quota.Reset<=now||quota.Reset>now+7*Day+60)return null;
        long start=quota.Reset-7*Day;
        var points=history.Where(s=>Math.Abs(s.Reset-quota.Reset)<=60&&s.At>=start-60&&s.At<=now)
            .OrderBy(s=>s.At).ThenBy(s=>s.Used).ToArray();
        if(points.Length==0)return null;
        var last=points.Last();
        var w=new Week{Reset=quota.Reset,Marker=RemainingPercent(quota.Reset-now),Daily=DailyInCycle(points,start),
            Used=100-quota.Remaining,Stale=now-last.At>10800};
        DateTime today=DateTimeOffset.FromUnixTimeSeconds(now).LocalDateTime.Date;
        if(w.Daily.ContainsKey(today))w.Today=w.Daily[today];
        if(w.Used>=100){w.Exhaust=last.At;return w;}
        if(w.Stale)return w;
        long cutoff=last.At-Day;
        var first=points.First(p=>p.At>=cutoff);
        w.Span=last.At-first.At;
        if(w.Span<7200)return w;
        w.Rate=Math.Max(0,w.Used-first.Used)*Day/w.Span;
        if(w.Rate>0&&quota.Remaining*Day/w.Rate<quota.Reset-now)
            w.Exhaust=now+(long)Math.Ceiling(quota.Remaining*Day/w.Rate);
        return w;
    }
}
}
