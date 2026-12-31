"""Validate bench logs, USB replay and optional Pico 2 register tests.
Run with Python 3 and one directory of result files. Hardware is not covered.
"""
import csv, json, sys
from pathlib import Path

def check(base):
    def require(ok, text):
        if not ok: raise ValueError(f'{base}/{profile} - {text}')
    def log(n):
        lines=(base/(n+'.log')).read_text().splitlines()
        return {a[0]:dict(i.split('=',1) for i in a[1:] if '=' in i)
                for a in map(str.split,lines) if a}, lines
    def replay(n):
        return json.loads((base/(n+'.json')).read_text())
    def series(n):
        with open(base/(n+'.csv')) as f: return list(csv.DictReader(f))
    def common(d,j):
        for section, keys in {
          'CONTROL':'watchdog_expired_at_ms event_drops',
          'PWM':'not_ready_ms out_of_range gas_nonidle_disarmed gas_idle_during_drive test_bad unexpected',
          'TRANSITION':'pending gas_after_disarm_ms disarm_to_neutral_max_ms',
          'CDC':'writes_dropped packets_dropped rx_rejected',
          'TRANSPORT':'pio_seq_gaps',
          'PIO':'bytes_dropped missing_records bad_frames blackbox_dropped'
        }.items():
            for key in keys.split():
                require(int(d[section][key])==0,section+'.'+key)
        require(d['CALIBRATION']['reloaded']==d['CALIBRATION']['boot_valid']=='1','calibration')
        require(d['CALIBRATION']['last_error']=='NONE','flash error')
        require(d['END']['preflight']=='1','preflight at end')
        require(j['sequenceGaps']==j['badFrames']==j['partialFrames']==0,'USB frame continuity')
        for k in ('rc','attitude','heartbeat','sysStatus','gpsRawInt','param','commandAck'):
            require(j['wire'][k]['count']==j['parser'][k]['count']>0,k+' decoding')
        require(j['paramLists']['complete']==int(d['CDC']['params_requested'])
                and j['paramLists']['incomplete']==j['paramLists']['invalid']==0,'parameter list')
        require(int(d['TRANSPORT']['voltage_mv'])==(65535 if profile in ('bench','default') else 12002),
                'battery voltage reporting')
    totals=[]
    for profile in ('continuous','default','battery','bench'):
        d,_=log(profile)
        j=replay(profile)
        r=series(profile)
        require(len(r)==7201 and all(int(row['ms'])==i*1000 for i,row in enumerate(r)), 'timestamps')
        require(int(d['RUN']['duration_ms'])==7200000 and int(d['CONTROL']['iterations'])==3600000
                   and int(d['CONTROL']['alarms'])==3600000 and int(d['PWM']['frames'])==360000,'length')
        for section, keys in {
           'HEALTH':'imu_bad_ms estimator_bad_ms numeric_bad_ms mag_absent_ms baro_absent_ms rx_invalid_ms failsafe_ms battery_critical_ms',
           'I2C':'mpu_failed mag_failed baro_failed',
           'SBUS':'bytes_dropped', 'CONTROL':'watchdog_expired_at_ms event_drops',
           'ARM':'absent_when_expected_ms',
           'TRANSITION':'pending gas_after_disarm_ms',
           'PWM':'not_ready_ms out_of_range gas_nonidle_disarmed gas_idle_during_drive test_bad unexpected',
           'CDC':'observed_down_ms heartbeat_over_3s_ms gcs_lost_ms writes_dropped packets_dropped rx_rejected unhealthy_reports',
           'PIO':'bytes_dropped missing_records bad_frames blackbox_dropped'}.items():
            for key in keys.split(): require(int(d[section][key])==0,section+'.'+key)
        require(d['END']['preflight']=='1','preflight')
        require(j['disconnects']==j['partialFrames']==j['badFrames']==0,'USB')
        require(j['wire']['heartbeat']['count']==j['parser']['heartbeat']['count']==int(d['HEARTBEAT']['count']),'heartbeat')
        require(j['wire']['heartbeat']['maxGapMs']<1100,'heartbeat gap')
        require(j['paramLists']['complete']==480 and j['paramLists']['incomplete']==0,'parameters')
        require(j['acks']['accepted']==dict(continuous=1,bench=360,default=600,battery=600)[profile] and not j['acks']['rejected'],'ACK')
        for chan in ('GP16','GP17','GP18'):
            require(int(d[chan]['tests'])==(0 if profile=='continuous' else 120),'servo command count')
            if profile!='bench':
                require(int(d[chan]['active_noncenter_frames'])>270000,chan)
        dma=d['MPU_DMA']
        if dma['enabled']=='1':
            require(int(dma['bursts']) >= int(d['MPU6050']['count']) > 0 and
                    dma['aborts']=='0' and dma['active']=='1','healthy MPU DMA path')
        else:
            require(dma['bursts']==dma['active']=='0','polling-only path')
        if profile=='continuous':
            require(all(a['armed']=='1' for a in r) and d['ARM']['off']=='0','disarm')
            changed=sum(all(a[k]!='1500' for k in ('gp16','gp17','gp18')) for a in r)
            require(changed>7000,'simultaneous outputs')
            require(int(d['SBUS']['frames_read'])==719277,'SBUS injected loss')
        if profile=='bench': require(d['GP19']['max']=='1000' and d['ARM']['on']=='0','bench safety')
        if profile in ('default','battery'): require(d['ARM']['on']==d['ARM']['off']=='120','arm cycles')
        common(d,j)
        require(int(d['TRANSPORT']['usb_paused_samples'])==0,'unexpected USB throttle')
        totals.append(int(d['CONTROL']['iterations']))
        print(f"{base.name}/{profile} OK, calibration reload={d['CALIBRATION']['reloaded']}, "
              f"gap={d['HEARTBEAT']['max_gap_ms']}ms, params={j['paramLists']['complete']}")
    print(f'Control iterations={sum(totals)}, simultaneous non-neutral snapshots={changed}/7201')
    for profile in ('board','reset','faults','radio','power','stall','overload','combined'):
        d,lines=log(profile)
        j=replay(profile)
        r=series(profile)
        common(d,j)
        require(j['disconnects']==(1 if profile=='faults' else 0),'disconnects')
        require(int(d['CONTROL']['iterations'])==int(d['RUN']['duration_ms'])//2,'control count')
        if profile in ('board','reset','faults','combined'):
            require(d['I2C']['mag_end']==d['I2C']['baro_end']=='1','aux recovery')
            require(r[-1]['imu_ok']==r[-1]['estimator_valid']=='1' and r[-1]['armed']=='0','end state')
            require(int(d['HEALTH']['mag_absent_ms'])>0 and int(d['HEALTH']['baro_absent_ms'])>0,
                    'missing injected faults')
            require(float(d['HEALTH']['roll_abs_max_deg'])<13,'roll overshoot')
        if profile in ('board','reset','combined'):
            bytime={int(row['ms']):row for row in r}
            cycles=10 if profile=='combined' else 1
            require(int(d['ARM']['off'])==int(d['ARM']['on'])==cycles,'unexpected rearm')
            for i in range(cycles):
                b=i*60000
                on,down,up=[bytime[b+t] for t in (10000,13000,15000)]
                require(on['armed']=='1' and down['armed']==up['armed']=='0','disarm')
                for key in ('imu_ok','estimator_valid','mag_present','baro_present','can_arm'):
                    require(down[key]=='0' and up[key]=='1',key+' recovery')
                require(up['gp19']==down['gp19']=='1000','throttle held')
        if profile in ('board','reset','combined','faults'):
            dma=d['MPU_DMA']
            if dma['enabled']=='1':
                require(int(dma['bursts'])>0 and int(dma['aborts'])>0 and
                        dma['active']=='0' and d['END']['preflight']=='1','DMA to polling recovery')
        if profile=='faults':
            require(j['acks']['rejected']==1 and d['ARM']['on']=='1','SBUS/re-arm')
            require(r[1160]['armed']=='0' and r[1160]['rx_valid']=='0','SBUS loss')
        if profile=='radio':
            require(r[1201]['armed']=='0' and d['ARM']['on']=='1','receiver failsafe')
        if profile=='power':
            require(d['ARM']['off']=='1' and int(d['HEALTH']['battery_critical_ms'])>0,'battery')
        if profile in ('stall','combined'):
            require(int(d['TRANSPORT']['usb_paused_samples'])>0 and
                    j['wire']['heartbeat']['maxGapMs']>=8000 and
                    j['wire']['heartbeat']['lastMs']>int(d['RUN']['duration_ms']),'CDC pause/recovery')
        if profile in ('overload','combined'):
            require(int(d['TRANSPORT']['pio_rate_limited'])>0,'radio scheduler')
            require(j['parser']['attitude']['count']>int(d['TRANSPORT']['pio_attitude'])*3,
                    'fast USB cadence')
        if profile=='combined': require(j['paramLists']['complete']==40,'all combined lists')
        print(profile, 'OK')
    profile='arm-comparison'
    if (base/(profile+'.json')).exists():
        a=replay(profile)
        require(len(a['calibration'])==3 and all(i['match'] for i in a['calibration']),'flash round trip')
        p=a['pwm']
        require([p[k][3] for k in ('initial','after_alarm','after_task','after_2ms')]==[1880,1000,1000,1000]
                and p['maintained_idle'],'PWM interleaving')
        cancel=a['cancel']
        require(cancel['initial'][3]==1880 and
                all(cancel[key]==[1500,1500,1500,1000]
                    for key in ('after_cancel','after_alarm','after_stale_frame')),
                'stale output after cancellation')
        print('Pico 2 ELF / two forced PIO orderings and three calibration trials OK')
    else: print('No ELF result supplied. This part was skipped.')
    print('Reproduction complete. No physical tests included.')
if __name__=='__main__':
    if len(sys.argv)!=2: raise SystemExit(__doc__)
    check(Path(sys.argv[1]))
