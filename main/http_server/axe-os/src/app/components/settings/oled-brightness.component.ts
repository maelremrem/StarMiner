import { Component, OnDestroy, OnInit, inject } from '@angular/core';
import { SystemApiService } from '../../services/system.service';
import type { Observable } from 'rxjs';
import { environment } from '../../../environments/environment';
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
  customLogo?:boolean;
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
  private mock=environment.mock ? inject(SystemApiService) : null;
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
  pages=['Connection','Statistics','Mining','Wi-Fi','Hashrate graph','ASIC temperature graph','VR temperature graph','AxeOS QR'];

  ngOnInit() {
    const controls:Observable<BrightnessStatus>=this.mock?.mockOperations() ?? this.http.get<BrightnessStatus>('/api/system/controls');
    controls.pipe(timeout(8000), takeUntil(this.destroy$))
      .subscribe({
        next: status => {
          const value = status.oledBrightness;
          if (status.oledBrightnessSupported && typeof value === 'number' && Number.isInteger(value) && value >= 10 && value <= 100) {
            this.brightness = this.saved = value;
            this.supported = true;
            this.hasLogo=!!status.customLogo;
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

  hasLogo=false;
  logo='';
  logoMessage='';
  async previewLogo(input:HTMLInputElement,canvas:HTMLCanvasElement){
    const file=input.files?.[0];
    input.value='';
    this.logo=this.logoMessage='';
    if(!file)return;
    try{
      if(file.size>1048576 || !['image/png','image/jpeg'].includes(file.type))throw Error();
      const image=await createImageBitmap(file);
      const ctx=canvas.getContext('2d')!;
      ctx.fillStyle='#000';
      ctx.fillRect(0,0,32,16);
      const scale=Math.min(32/image.width,16/image.height);
      const w=image.width*scale,h=image.height*scale;
      ctx.drawImage(image,(32-w)/2,(16-h)/2,w,h);
      image.close();
      const pixels=ctx.getImageData(0,0,32,16);
      const bytes=new Uint8Array(64);
      const data=pixels.data;
      for(let i=0;i<512;i++){
        const j=i*4;
        const lit=data[j]*0.299+data[j+1]*0.587+data[j+2]*0.114>=128;
        data[j]=data[j+1]=data[j+2]=lit?255:0;
        if(lit)bytes[i>>3]|=128>>(i%8);
      }
      if(!bytes.some(v=>v))throw Error();
      ctx.putImageData(pixels,0,0);
      this.logo=Array.from(bytes,v=>v.toString(16).padStart(2,'0')).join('');
    }catch{this.logoMessage='Choose a bright PNG or JPEG up to 1 MB.';}
  }

  saveLogo(value:string){
    if(this.saving || !this.supported || !/^([a-f0-9]{128})?$/.test(value))return;
    this.saving=true;
    this.http.post('/api/system/controls',{bootLogo:value}).pipe(timeout(8000),takeUntil(this.destroy$))
      .subscribe({
        next:()=>{this.hasLogo=!!value;this.logo='';this.saving=false;this.logoMessage='Saved for next boot.';},
        error:()=>{this.saving=false;this.logoMessage='Could not save OLED layout.';}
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
    return !!s && valid(s.pages,1,255)&&valid(s.interval,5,60)&&valid(s.night,0,1)&&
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
