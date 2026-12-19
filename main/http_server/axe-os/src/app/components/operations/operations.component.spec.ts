import { OPERATIONS_DEMO } from '../../services/system.service';
import { TestBed } from '@angular/core/testing';
import { provideHttpClient } from '@angular/common/http';
import { provideHttpClientTesting, HttpTestingController } from '@angular/common/http/testing';
import { OperationsComponent } from './operations.component';

describe('Operations', () => {
  let page: OperationsComponent;
  let http: HttpTestingController;
  const settings = {quiet:1,schedule:1,start:1320,end:420,sleep:0,page:1,cap:21,watchdog:1,efficient:1};

  beforeEach(() => {
    TestBed.configureTestingModule({
      imports:[OperationsComponent],
      providers:[{provide:OPERATIONS_DEMO,useValue:null},provideHttpClient(),provideHttpClientTesting()]
    });
    page = TestBed.createComponent(OperationsComponent).componentInstance;
    http = TestBed.inject(HttpTestingController);
  });

  afterEach(() => http.verify());

  it('only stages safe imported settings and preserves the lock', async () => {
    page.cfg={lock:1};
    const restore = async (cap:number) => {
      const file = new File([JSON.stringify({format:'starminer-ops-v1',settings:{...settings,lock:0,cap,stratumUser:'invalid'}})],'test.json');
      await page.restore({files:[file],value:'test.json'} as unknown as HTMLInputElement);
    };
    await restore(28);
    expect(page.dirty).toBe(false);
    await restore(22);
    expect(page.cfg).toEqual({...settings,cap:22,lock:1});
    expect(page.dirty).toBe(true);
    expect(page.time('start')).toBe('22:00');
  });

  it('exports only whitelisted diagnostic fields and uses the same temperature colors as the dashboard', async () => {
    const reading=page.refresh();
    http.expectOne('/api/system/controls').flush({
      settings, confirmation:123456, bootId:42, oledBrightness:35,
      journal:[{event:'private data'}]
    });
    http.expectOne('/api/system/info').flush({
      version:'1.0.0',ASICModel:'BM1370',vrTemp:62,power:22,ssid:'private ssid',
      hostname:'private host',macAddr:'private mac',ipv4:'private ip',stratumUser:'private wallet',
      pools:[{url:'private pool',password:'private password'}],
      autoTune:{profile:'eco',phase:'stable',reason:'private reason',bestJth:16}
    });
    await reading;
    const report=JSON.stringify(page.diagnosticSnapshot());
    expect(report).toContain('"vrTemp":62');
    expect(report).toContain('"oledBrightness":35');
    expect(report).toContain('"bestJth":16');
    expect(report).not.toContain('private');
    expect(report).not.toContain('confirmation');
    expect(report).not.toContain('bootId');
    page.metric=1;
    expect(page.historyColor).toBe('#14b8a6');
    page.metric=4;
    expect(page.historyColor).toBe('#ef4444');
    page.metric=3;
    expect(page.historyColor).toBe('#f59e0b');
  });

  it('validates custom profile bounds and launches only a whitelisted benchmark request', async () => {
    const preset={profile:1,maxMHz:500,minMv:1100,target:20,adaptive:1};
    const performance={supported:true,profiles:[preset],benchmarkStatus:'idle',results:[]};
    const reading=page.refresh();
    http.expectOne('/api/system/controls').flush({settings,performance});
    http.expectOne('/api/system/info').flush({autoTune:{busy:false}});
    await reading;
    expect(page.performance).toEqual(preset);
    page.performance.maxMHz=625;
    expect(page.validPerformance).toBeFalse();
    await page.performanceCommand('benchmarkStart');
    http.expectNone('/api/system/controls');
    page.loadPreset();
    const start=page.performanceCommand('benchmarkStart');
    const req=http.expectOne('/api/system/controls');
    expect(req.request.body).toEqual({benchmarkStart:preset});
    req.flush({});
    await Promise.resolve();
    http.expectOne('/api/system/controls').flush({settings,performance});
    http.expectOne('/api/system/info').flush({autoTune:{busy:true}});
    await start;
    await page.performanceCommand('performanceStart');
    http.expectNone('/api/system/controls');
  });

  it('stages bounded profiles without sending requests', async () => {
    const load=async (target:number)=>{
      const data={format:'starminer-profile-v1',profile:1,maxMHz:500,minMv:1060,target,adaptive:1};
      const file=new File([JSON.stringify(data)],'preset.json');
      await page.importPreset({files:[file],value:'preset.json'} as unknown as HTMLInputElement);
    };
    await load(21);
    await load(27);
    expect(page.performance.target).toBe(21);
    http.expectNone('/api/system/controls');
  });

  it('preserves gaps and a shared temperature scale while zooming', () => {
    const points=[[0,1,1,54,76],[300,2,2,55,77],[1500,3,3,56,78],[1800,4,4,57,79]];
    page.history={device:'test',events:[],kwh:0,seconds:0,points,hours:[points[0]]};
    page.metric=3;
    expect(page.plot.high).toBe(79);
    expect(page.plot.other?.match(/M/g)?.length).toBe(2);
    expect(page.heatmap[0].cells[1].value).toBeNull();
    page.zoom=50;
    page.offset=100;
    expect(page.plot.start).toBe(1500);
  });

  it('filters the journal without dropping entries or clearing active alerts', async () => {
    const read=page.refresh();
    http.expectOne('/api/system/controls').flush({
      settings,healthFlags:2,journal:[{event:'fan_low'},{event:'validated'},{event:'health_clear'}]
    });
    http.expectOne('/api/system/info').flush({});
    await read;
    page.alertsOnly=true;
    expect(page.entries.map(e=>e.event)).toEqual(['fan_low','health_clear']);
    expect(page.alerts.length).toBe(1);
    page.alertsOnly=false;
    expect(page.entries.length).toBe(3);
  });

  it('preserves edits while polling a device', async () => {
    page.dirty=true;
    page.cfg={cap:18};
    const reading=page.refresh();
    http.expectOne('/api/system/controls').flush({settings});
    http.expectOne('/api/system/info').flush({hashRate_1h:1200,networkDifficulty:1e14});
    await reading;
    expect(page.cfg['cap']).toBe(18);
    expect(page.odds || 0).toBeGreaterThan(0);
  });
});
