"""Read-only synthetic dashboard data; never connects to PostgreSQL."""
from datetime import datetime, timezone, timedelta
from math import sin


def dashboard_demo(buoy_id, hours):
    now = datetime.now(timezone.utc).replace(second=0, microsecond=0)
    now -= timedelta(minutes=now.minute % 5)
    specs = [('ph','ph','pH',7.4,.08,12), ('turb','turbidity','NTU',28,2,15), ('ammonia','ammonia','mg/L',.62,.02,8), ('temp','temperature','°C',24.6,.5,30)]
    def value(spec, n):
        return round(spec[3]+spec[4]*sin(n/spec[5])-(.42*min(n/288,1) if spec[1]=='ammonia' else 0), 3)
    def stamp(n): return (now-timedelta(minutes=5*n)).isoformat()
    sensors = [dict(sensor_id=f'{buoy_id}-{s[0]}',buoy_id=buoy_id,type=s[1],unit=s[2],time_interval=300,value=value(s,0),previous=value(s,288),timestamp=stamp(0)) for s in specs]
    step = {24:1,168:12,720:48}[hours]
    trends = [dict(type=s[1],timestamp=stamp(n),value=round(sum(value(s,i) for i in range(n,n+step))/step,3)) for n in range(hours*12-step,-1,-step) for s in specs]
    recent = [dict(type=s[1],timestamp=stamp(n),value=value(s,n)) for n in range(10) for s in specs]
    alerts = [dict(alert_id=i,sensor_id=f'{buoy_id}-{suffix}',type=kind,unit=unit,severity=severity,status='active',trigger_time=stamp(n)) for i,suffix,kind,unit,severity,n in [(1,'ammonia','ammonia','mg/L','high',3),(2,'turb','turbidity','NTU','warning',6)]]
    return dict(buoy=dict(buoy_id=buoy_id,name='Willow Pond',location='Willow Pond',connection_status='Online',battery_level=86),sensors=sensors,trends=trends,recent=recent,alerts=alerts,demo=True)
