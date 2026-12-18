import { Component, OnDestroy, OnInit, inject } from '@angular/core';
import { SystemApiService } from '../../services/system.service';
import type { Observable } from 'rxjs';
import { environment } from '../../../environments/environment';
import { HttpClient } from '@angular/common/http';
import { DatePipe, DecimalPipe } from '@angular/common';
import { FormsModule } from '@angular/forms';
import { firstValueFrom, timeout } from 'rxjs';
import { SystemInfo } from '../../generated/models';
import { getHttpErrorMessage } from '../../utils/error-handler';
import { TEMPERATURE_CHART_COLORS } from 'src/models/chart-labels';

type Config = Record<string, number>;
interface Point { mhz:number; mv:number }
interface PerformanceOptions {profile:number; maxMHz:number; minMv:number; target:number; adaptive:number}
interface BenchmarkResult extends Point {watts:number; hashrate:number; error:number; jth:number}
interface PerformanceStatus {
  supported:boolean; profiles:PerformanceOptions[]; active?:PerformanceOptions;
  benchmarkStatus:'idle'|'running'|'complete'|'aborted'; results:BenchmarkResult[];
}
interface Ops {
  healthFlags?:number; crashes?:number; recovery?:boolean; previousSettings?:Config;
  performance?:PerformanceStatus;
  settings:Config; signedUpdates:boolean; clockReady:boolean; storageError:boolean;
  quietActive:boolean; saved:Point[]; confirmation:number;
  oledBrightness?:number; oledBrightnessSupported?:boolean;
  journal:(Point & {event:string;second:number;jth:number})[];
}
interface HistoryData {
  hours?:number[][];
  profiles?:[string,number,number,number,number][];
  points:number[][]; events:{event_type:string;timestamp:number;difficulty?:number}[];
  kwh:number; seconds:number; device:string;
}
const range:Record<string,number[]> = {
  quiet:[0,1],schedule:[0,1],start:[0,1439],end:[0,1439],sleep:[0,1],page:[0,3],
  watchdog:[0,1],cap:[18,27],efficient:[0,1]
};

@Component({
  selector:'app-operations', standalone:true, imports:[DatePipe,DecimalPipe,FormsModule],
  templateUrl:'./operations.component.html',styleUrls:['./operations.component.scss']
})
export class OperationsComponent implements OnInit, OnDestroy {
  private mock=environment.mock ? inject(SystemApiService) : null;
  private http=inject(HttpClient);
  private timer?: ReturnType<typeof setInterval>;
  private reading=false;
  fr=(localStorage.getItem('axe-language') || navigator.language).startsWith('fr');
  t(en:string,fr:string){return this.fr?fr:en;}
  ops?:Ops;
  info?:SystemInfo;
  cfg:Config={};
  dirty=false;
  busy=false;
  error='';
  notice='';
  bridge=localStorage.getItem('axe-history') || '';
  price=Number(localStorage.getItem('axe-price') || '0.20');
  days=1;
  metric=1;
  history?:HistoryData;
  zoom=100;
  offset=0;
  overlay=true;
  readonly colors=TEMPERATURE_CHART_COLORS;
  historyError='';
  profiles=['Eco','Balanced','Performance'];
  slot=1;
  performance:PerformanceOptions={profile:1,maxMHz:500,minMv:1060,target:20,adaptive:1};
  performanceLoaded=false;
  performanceNotice='';
  get maxPerformanceMHz(){return [500,575,625][this.performance.profile-1] || 500;}
  get maxPerformanceWatts(){return [22,25,27][this.performance.profile-1] || 22;}
  get validPerformance(){
    const p=this.performance;
    return [1,2,3].includes(p.profile) && Number.isInteger(p.maxMHz) && p.maxMHz>=400 &&
      p.maxMHz<=this.maxPerformanceMHz && p.maxMHz%25===0 &&
      Number.isInteger(p.minMv) && p.minMv>=1060 && p.minMv<=1150 && p.minMv%10===0 &&
      Number.isInteger(p.target) && p.target>=18 && p.target<=this.maxPerformanceWatts &&
      [0,1].includes(p.adaptive);
  }
  get alerts(){
    const flags=this.ops?.healthFlags ?? 0;
    return [
      this.t('Check fan speed','Vérifie la ventilation'),
      this.t('Unstable supply voltage','Tension d’entrée instable'),
      this.t('Low hashrate','Débit faible'),
      this.t('Temperature warning','Température élevée'),
      this.t('Invalid temperature reading','Sonde de température invalide')
    ].filter((_,i)=>flags & (1<<i));
  }

  exportPreset(){
    if(!this.validPerformance)return;
    const {profile,maxMHz,minMv,target,adaptive}=this.performance;
    this.download('starminer-profile.json',{format:'starminer-profile-v1',profile,maxMHz,minMv,target,adaptive});
  }

  async importPreset(input:HTMLInputElement){
    const file=input.files?.[0];input.value='';if(!file)return;
    try{
      if(file.size>1024)throw Error();
      const raw=JSON.parse(await file.text());
      if(raw.format!=='starminer-profile-v1' || Object.keys(raw).length!==6)throw Error();
      const {profile,maxMHz,minMv,target,adaptive}=raw;
      const previous=this.performance;
      this.performance={profile,maxMHz,minMv,target,adaptive};
      if(!this.validPerformance){this.performance=previous;throw Error();}
      this.performanceNotice=this.t('Review then save','Vérifie les valeurs puis enregistre');
    }catch{this.performanceNotice=this.t('Invalid profile','Profil invalide');}
  }

  loadPreset(){
    const p=this.ops?.performance?.profiles[this.slot-1];
    if(p)this.performance={...p};
    this.performanceNotice='';
  }
  changePerformanceProfile(profile:number){
    this.performance.profile=profile;
    this.performance.maxMHz=Math.min(this.performance.maxMHz,this.maxPerformanceMHz);
    this.performance.target=Math.min(this.performance.target,this.maxPerformanceWatts);
  }
  async performanceCommand(command:'performanceSave'|'performanceStart'|'benchmarkStart'){
    if(this.busy || this.info?.autoTune?.busy || !this.ops?.performance?.supported || !this.validPerformance)return;
    const options={...this.performance};
    this.busy=true;this.performanceNotice='';
    try{
      const payload=command==='performanceSave'?{...options,slot:this.slot}:options;
      await firstValueFrom(this.http.post('/api/system/controls',{[command]:payload}).pipe(timeout(8000)));
      this.performanceNotice=this.t('Request accepted','Demande acceptée');
      await this.refresh();
    }catch(e){this.performanceNotice=getHttpErrorMessage(e);}
    finally{this.busy=false;}
  }
  async stopPerformance(){
    if(this.busy)return;
    this.busy=true;
    try{
      await firstValueFrom(this.http.patch('/api/system',{autoTune:'off'},{responseType:'text'}).pipe(timeout(8000)));
      this.performanceNotice=this.t('Stop requested. Resume manually.','Arrêt demandé. Reprise manuelle.');
      await this.refresh();
    }catch(e){this.performanceNotice=getHttpErrorMessage(e);}
    finally{this.busy=false;}
  }
  get bestBenchmark(){
    return this.ops?.performance?.results.reduce<BenchmarkResult|undefined>((best,r)=>!best || r.jth<best.jth?r:best,undefined);
  }
  exportBenchmark(){
    if(this.ops?.performance?.results.length)
      this.download('starminer-benchmark.json',{format:'starminer-benchmark-v1',status:this.ops.performance.benchmarkStatus,results:this.ops.performance.results});
  }
  units=['','GH/s','W','°C','°C'];
  flags=[
    ['quiet','Quiet mode','Mode silencieux'],
    ['schedule','Quiet hours (UTC)','Plage silencieuse (UTC)'],
    ['sleep','Sleep display during quiet hours','Éteindre l’écran en mode silencieux'],
    ['efficient','Prefer best measured J/TH','Privilégier le meilleur rendement mesuré'],
    ['watchdog','Pause after 120 s without hashing','Pause après 120 s sans calcul'],
    ['lock','Require BOOT confirmation for pool changes','Confirmer les changements de pool avec BOOT']
  ];
  ngOnInit(){this.refresh();this.timer=setInterval(()=>this.refresh(),5000);if(this.bridge)this.loadHistory();}
  ngOnDestroy(){clearInterval(this.timer);}
  language(){localStorage.setItem('axe-language',this.fr?'en':'fr');location.reload();}
  async refresh(){
    if(this.reading)return;
    this.reading=true;
    try{
      const controls:Observable<Ops>=this.mock?.mockOperations() ?? this.http.get<Ops>('/api/system/controls');
      const [ops,info]=await Promise.all([
        firstValueFrom(controls.pipe(timeout(7000))),
        firstValueFrom((this.mock?.getInfo() ?? this.http.get<SystemInfo>('/api/system/info')).pipe(timeout(7000)))]);
      this.ops=ops;this.info=info;
      if(!this.performanceLoaded && ops.performance?.supported){this.loadPreset();this.performanceLoaded=true;}
      if(!this.dirty)this.cfg={...ops.settings};
      this.error='';
    }catch{this.error=this.t('Device unavailable','Appareil indisponible');}
    finally{this.reading=false;}
  }
  async apply(body:Config){
    if(this.busy)return;
    this.busy=true;
    this.notice='';
    try{
      await firstValueFrom(this.http.post('/api/system/controls',body).pipe(timeout(8000)));
      if(!body['recall'])this.dirty=false;
      this.notice=this.t('Request accepted','Demande acceptée');
      await this.refresh();
    }catch(e){this.notice=getHttpErrorMessage(e);}
    finally{this.busy=false;}
  }
  time(key:string){const m=this.cfg[key];return [Math.floor(m/60),m%60].map(n=>String(n).padStart(2,'0')).join(':');}
  changeTime(key:string,v:string){
    if(!v)return;
    const [h,m]=v.split(':').map(Number);this.cfg[key]=h*60+m;this.dirty=true;
  }
  storePrice(){
    if(!Number.isFinite(this.price)||this.price<0)this.price=0;
    localStorage.setItem('axe-price',String(this.price));
  }
  get odds(){
    const d=Number(this.info?.networkDifficulty),h=Number(this.info?.hashRate_1h);
    return d>0 && h>0 ? -100*Math.expm1(-h*1e9*365*86400/(d*2**32)):null;
  }
  diagnosticSnapshot(){
    if(!this.ops || !this.info)return null;
    const i=this.info, o=this.ops, at=i.autoTune;
    return {
      format:'starminer-diagnostic-v1',
      device:{firmware:i.version,axeOS:i.axeOSVersion,board:i.boardVersion,asic:i.ASICModel,display:i.display,nominalVoltage:i.nominalVoltage},
      measurements:{
        uptimeSeconds:i.uptimeSeconds,hashRate:i.hashRate,hashRate_1h:i.hashRate_1h,expectedHashrate:i.expectedHashrate,
        power:i.power,voltage:i.voltage,current:i.current,coreVoltage:i.coreVoltageActual,
        frequency:i.actualFrequency,asicTemp:i.temp,asicTemp2:i.temp2,vrTemp:i.vrTemp,
        fanrpm:i.fanrpm,fan2rpm:i.fan2rpm,fanspeed:i.fanspeed,errorPercentage:i.errorPercentage,
        sharesAccepted:i.sharesAccepted,sharesRejected:i.sharesRejected,miningPaused:i.miningPaused,overheat:i.overheat_mode
      },
      autoTune:at?{
        profile:at.profile,phase:at.phase,busy:at.busy,frequency:at.frequency,voltage:at.voltage,
        stableFrequency:at.stableFrequency,stableVoltage:at.stableVoltage,bestJth:at.bestJth
      }:undefined,
      health:{flags:o.healthFlags,crashes:o.crashes,recovery:o.recovery},
      controls:{quietActive:o.quietActive,storageError:o.storageError,signedUpdates:o.signedUpdates,
        oledBrightness:o.oledBrightness, oledBrightnessSupported:o.oledBrightnessSupported}
    };
  }
  exportDiagnostic(){
    const snapshot=this.diagnosticSnapshot();
    if(snapshot)this.download('starminer-diagnostic.json',snapshot);
  }
  private download(filename:string,data:unknown){
    const blob=new Blob([JSON.stringify(data,null,2)],{type:'application/json'});
    const url=URL.createObjectURL(blob);
    const a=document.createElement('a');a.download=filename;a.href=url;
    a.click();setTimeout(()=>URL.revokeObjectURL(url),1000);
  }
  backup(){
    if(!this.ops)return;
    const settings=Object.fromEntries(Object.keys(range).map(k=>[k,this.ops!.settings[k]]));
    this.download('starminer-settings.json',{format:'starminer-ops-v1',settings});
  }
  async restore(input:HTMLInputElement){
    const file=input.files?.[0];input.value='';if(!file)return;
    try{
      if(file.size>4096)throw Error();
      const raw=JSON.parse(await file.text());
      if(raw.format!=='starminer-ops-v1')throw Error();
      this.stageBackup(raw.settings);
    }catch{this.notice=this.t('Invalid backup','Sauvegarde invalide');}
  }
  stageBackup(settings:Config){
    const next={...this.cfg};
    for(const [key,[min,max]] of Object.entries(range)){
      const n=settings?.[key];
      if(!Number.isInteger(n)||n<min||n>max){
        this.notice=this.t('Invalid backup','Sauvegarde invalide');
        return;
      }
      next[key]=n;
    }
    this.cfg=next;this.dirty=true;this.notice=this.t('Review then save','Vérifie les valeurs puis enregistre');
  }

  async loadHistory(){
    this.zoom=100;this.offset=0;
    this.historyError='';this.history=undefined;
    if(!this.bridge){localStorage.removeItem('axe-history');return;}
    try{
      const url=new URL(this.bridge);
      if(!['http:','https:'].includes(url.protocol)||url.username||url.password)throw Error();
      const days=this.days;
      const data=await firstValueFrom(this.http.get<HistoryData>(url.origin+'/history/'+days).pipe(timeout(8000)));
      if(!Array.isArray(data.points)||!Array.isArray(data.events)||data.points.length>1000)throw Error();
      for(const rows of [data.points,data.hours??[]]){
        if(!Array.isArray(rows)||rows.length>1000||rows.some(r=>!Array.isArray(r)||r.length!==5||!r.every(Number.isFinite)))throw Error();
      }
      if(data.profiles && (!Array.isArray(data.profiles)||data.profiles.length>3 ||
        data.profiles.some(r=>!Array.isArray(r)||r.length!==5||!r.slice(1).every(Number.isFinite))))throw Error();
      if(days===this.days){this.history=data;localStorage.setItem('axe-history',url.origin);}
    }catch{this.historyError=this.t('Check the bridge URL and permitted origin','Vérifie l’adresse du service et l’origine autorisée');}
  }
  get historyColor(){
    return (this.metric===4 ? TEMPERATURE_CHART_COLORS.vrTemp :
      this.metric===3 ? TEMPERATURE_CHART_COLORS.asicTemp : undefined) ?? 'currentColor';
  }
  get heatmap(){
    const hours=this.history?.hours??[];
    const values=hours.map(r=>r[this.metric]);
    const lo=Math.min(...values),hi=Math.max(...values);
    const days=new Map<number,(number|null)[]>();
    for(const row of hours){
      const day=Math.floor(row[0]/86400)*86400;
      if(!days.has(day))days.set(day,Array(24).fill(null));
      days.get(day)![Math.floor((row[0]-day)/3600)]=row[this.metric];
    }
    return Array.from(days,([day,cells])=>({day,cells:cells.map(value=>({
      value,alpha:value===null?0.06:0.25+0.75*(value-lo)/(hi-lo||1)
    }))}));
  }

  get plot(){
    const all=this.history?.points||[];
    const count=Math.max(2,Math.ceil(all.length*this.zoom/100));
    const first=Math.max(0,Math.floor((all.length-count)*this.offset/100));
    const rows=all.slice(first,first+count);
    const second=this.overlay && this.metric>=3 ? 7-this.metric : 0;
    const values=rows.flatMap(r=>second?[r[this.metric],r[second]]:[r[this.metric]]);
    const low=Math.min(...values), high=Math.max(...values);
    const start=rows[0]?.[0], span=(rows[rows.length-1]?.[0]-start)||1;
    const path=(metric:number)=>rows.map((r,i)=>{
      const gap=!i || (r[0]-rows[i-1][0])>({1:600,7:3600,30:14400}[this.days]||600);
      return (gap?'M':'L')+((r[0]-start)*700/span)+','+(148-(r[metric]-low)*144/(high-low||1));
    }).join(' ');
    return {low,high,line:path(this.metric),other:second?path(second):null,start,end:start+span};
  }
}
