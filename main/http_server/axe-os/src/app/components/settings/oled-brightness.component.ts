import { Component, OnDestroy, OnInit, inject } from '@angular/core';
import { HttpClient } from '@angular/common/http';
import { Subject, takeUntil, timeout } from 'rxjs';
import { translate } from 'src/app/language';
import { FormsModule } from '@angular/forms';
import { SliderComponent } from '../slider/slider.component';

interface OledStudio {
  pages:number; interval:number; night:number; start:number; end:number;
  night_level:number; idle_seconds:number; idle_level:number;
}

interface BrightnessStatus {
  oledStudio?:OledStudio;
  clockReady?:boolean;
  oledNightActive?:boolean;
  settings?:{page?:number};
  oledBrightness?: number;
  oledBrightnessSupported?: boolean;
}

@Component({
  selector: 'app-oled-brightness',
  standalone: true,
  imports: [FormsModule, SliderComponent],
  templateUrl: './oled-brightness.component.html'
})
export class OledBrightnessComponent implements OnInit, OnDestroy {
  private http = inject(HttpClient);
  private destroy$ = new Subject<void>();
  readonly tr = translate;
  supported = false;
  brightness = 50;
  saved = 50;
  saving = false;
  error = '';
  notice = '';
  studio?:OledStudio;
  studioSaved='';
  studioNotice='';
  clockReady=false;
  fixedPage=false;
  pages=['Connection','Statistics','Mining','Wi-Fi','Hashrate graph','ASIC temperature graph','VR temperature graph'];

  ngOnInit() {
    this.http.get<BrightnessStatus>('/api/system/controls').pipe(timeout(8000), takeUntil(this.destroy$))
      .subscribe({
        next: status => {
          const value = status.oledBrightness;
          if (status.oledBrightnessSupported && typeof value === 'number' && Number.isInteger(value) && value >= 10 && value <= 100) {
            this.brightness = this.saved = value;
            this.supported = true;
            if(status.oledStudio){this.studio={...status.oledStudio};this.studioSaved=JSON.stringify(this.studio);}
            this.clockReady=!!status.clockReady;
            this.fixedPage=!!status.settings?.page;
          }
        },
        error: () => { this.error = 'Could not load OLED settings.'; }
      });
  }

  save() {
    const value = this.brightness;
    if (!this.supported || this.saving || value === this.saved || !Number.isInteger(value) || value < 10 || value > 100) return;
    this.saving = true;
    this.error = this.notice = '';
    this.http.post('/api/system/controls', { oledBrightness: value }).pipe(timeout(8000), takeUntil(this.destroy$))
      .subscribe({
        next: () => {
          this.saved = value;
          this.saving = false;
          this.notice = 'OLED brightness saved.';
        },
        error: () => {
          this.saving = false;
          this.error = 'Could not save OLED brightness.';
        }
      });
  }

  togglePage(index:number){
    if(!this.studio)return;
    const mask=this.studio.pages^(1<<index);
    if(mask)this.studio.pages=mask;
  }

  get studioJson(){return JSON.stringify(this.studio);}

  pageEnabled(index:number){return !!(this.studio && (this.studio.pages & (1<<index)));}

  get studioValid(){
    const s=this.studio;
    const valid=(v:number,min:number,max:number)=>Number.isInteger(v)&&v>=min&&v<=max;
    return !!s && valid(s.pages,1,127)&&valid(s.interval,5,60)&&valid(s.night,0,1)&&
      valid(s.start,0,1439)&&valid(s.end,0,1439)&&(!s.night||s.start!==s.end)&&
      valid(s.night_level,10,100)&&valid(s.idle_level,10,100)&&
      (s.idle_seconds===0||valid(s.idle_seconds,15,600));
  }

  time(minute:number){
    return [Math.floor(minute/60),minute%60].map(n=>String(n).padStart(2,'0')).join(':');
  }

  changeTime(key:'start'|'end',value:string){
    if(!this.studio || !/^\d{2}:\d{2}$/.test(value))return;
    const [h,m]=value.split(':').map(Number);
    this.studio[key]=h*60+m;
  }

  saveStudio(){
    if(!this.supported || !this.studio || !this.studioValid || this.saving ||
      JSON.stringify(this.studio)===this.studioSaved)return;
    const payload={...this.studio};
    this.saving=true;this.studioNotice='';
    this.http.post('/api/system/controls',{oledStudio:payload}).pipe(timeout(8000),takeUntil(this.destroy$))
      .subscribe({
        next:()=>{this.studioSaved=JSON.stringify(payload);this.saving=false;this.studioNotice='OLED layout saved.';},
        error:()=>{this.saving=false;this.studioNotice='Could not save OLED layout.';}
      });
  }

  ngOnDestroy() {
    this.destroy$.next();
    this.destroy$.complete();
  }
}
