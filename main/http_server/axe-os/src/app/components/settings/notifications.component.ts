import { Component, OnDestroy, OnInit, inject } from '@angular/core';
import { HttpClient, HttpErrorResponse } from '@angular/common/http';
import { FormsModule } from '@angular/forms';
import { Subject, of, timer } from 'rxjs';
import { catchError, exhaustMap, takeUntil, timeout } from 'rxjs/operators';
import { translate } from 'src/app/language';

export interface NotificationConfig {
  available: boolean; enabled: boolean; french: boolean; allowHttp: boolean;
  url: string; hasTopic: boolean; hasToken: boolean; events: number;
  duration: number; asicTemp: number; vrTemp: number; errorPercent: number;
  hashPercent: number; powerW: number; pending: number;
  delivery: string; testStatus: string; httpCode: number;
  clockReady: boolean; connected: boolean;
}

@Component({
  selector: 'app-notifications',
  standalone: true,
  imports: [FormsModule],
  templateUrl: './notifications.component.html',
})
export class NotificationsComponent implements OnInit, OnDestroy {
  private http = inject(HttpClient);
  private destroy$ = new Subject<void>();
  readonly tr = translate;
  readonly path = '/api/system/notifications';
  readonly events = [
    'High ASIC temperature', 'High VRM temperature', 'High ASIC error rate',
    'Low hashrate', 'High power consumption', 'Low fan speed', 'Unstable power supply',
    'Invalid sensor', 'Hardware fault or safety stop', 'Recovery mode', 'Pool unavailable',
    'Wi-Fi connection lost', 'Block candidate found!', 'New difficulty record',
    'Pool failover changed', 'Back to normal',
  ];
  readonly thresholds = [
    { key:'asicTemp', label:'ASIC temperature threshold (°C)', min:30, max:95, step:1, bit:0 },
    { key:'vrTemp', label:'VRM temperature threshold (°C)', min:40, max:120, step:1, bit:1 },
    { key:'errorPercent', label:'ASIC error threshold (%)', min:0.5, max:100, step:0.1, bit:2 },
    { key:'hashPercent', label:'Minimum expected hashrate (%)', min:10, max:95, step:1, bit:3 },
    { key:'powerW', label:'Power threshold (W)', min:5, max:100, step:1, bit:4 },
    { key:'duration', label:'Alert duration (seconds)', min:10, max:3600, step:1, bit:-1 },
  ] as const;
  status?: NotificationConfig;
  form?: NotificationConfig;
  topic = '';
  token = '';
  clearTopic = false;
  clearToken = false;
  busy = false;
  loaded = false;
  notice = '';
  error = '';
  private saved = '';

  ngOnInit() {
    timer(0, 4000).pipe(exhaustMap(() => this.http.get<NotificationConfig>(this.path).pipe(
      timeout(7000), catchError(() => of(null)))), takeUntil(this.destroy$))
      .subscribe(value => {
        this.loaded = true;
        if (!value || typeof value.enabled !== 'boolean') {
          if (!this.form) this.error = 'Notifications are unavailable. Update StarMiner firmware.';
          return;
        }
        if (this.busy) return;
        this.status = value;
        if (!this.form) this.apply(value);
      });
  }

  private apply(value: NotificationConfig) {
    this.status = value;
    this.form = {...value};
    this.saved = JSON.stringify(this.payload());
    this.topic = this.token = '';
    this.clearTopic = this.clearToken = false;
    this.error = '';
  }

  get serverChanged() { return !!this.form && this.form.url !== this.status?.url; }
  eventEnabled(bit: number) { return !!(this.form && (this.form.events & (1 << bit))); }

  toggle(bit: number, checked: boolean) {
    if (!this.form) return;
    this.form.events = checked ? this.form.events | (1 << bit) : this.form.events & ~(1 << bit);
  }

  payload() {
    const f = this.form!;
    const out: Record<string, string | boolean | number> = {
      enabled:f.enabled, french:f.french, allowHttp:f.allowHttp, url:f.url, events:f.events,
      duration:f.duration, asicTemp:f.asicTemp, vrTemp:f.vrTemp, errorPercent:f.errorPercent,
      hashPercent:f.hashPercent, powerW:f.powerW,
    };
    if (this.clearTopic) out['topic'] = '';
    else if (this.topic) out['topic'] = this.topic;
    if (this.clearToken) out['token'] = '';
    else if (this.token) out['token'] = this.token;
    return out;
  }

  get dirty() { return !!this.form && JSON.stringify(this.payload()) !== this.saved; }

  get valid() {
    const f = this.form;
    if (!f || !/^https?:\/\/[a-zA-Z0-9][a-zA-Z0-9.-]*(?::[0-9]{1,5})?(?:\/[a-zA-Z0-9._/-]*)?$/.test(f.url)
      || f.url.length >= 192) return false;
    const topic = !this.clearTopic && (this.topic || (!this.serverChanged && f.hasTopic));
    const token = !this.clearToken && (this.token || (!this.serverChanged && f.hasToken));
    if (f.enabled && !topic || this.topic && !/^[a-zA-Z0-9_-]{1,64}$/.test(this.topic) ||
      this.token && !/^[a-zA-Z0-9_.~-]{1,127}$/.test(this.token)) return false;
    if (f.url.startsWith('http:') && (!f.allowHttp || token)) return false;
    return this.thresholds.every(t => Number.isFinite(f[t.key]) && f[t.key]>=t.min &&
      f[t.key]<=t.max && (t.step!==1 || Number.isInteger(f[t.key])));
  }

  private fail(err: HttpErrorResponse) {
    this.busy = false;
    this.error = typeof err.error?.message === 'string' ? err.error.message : 'Notification request failed.';
  }

  save() {
    if (!this.valid || !this.dirty || this.busy || !this.status?.available) return;
    this.busy = true; this.notice = this.error = '';
    this.http.patch<NotificationConfig>(this.path,this.payload()).pipe(timeout(8000), takeUntil(this.destroy$))
      .subscribe({ next: value => {
        this.topic = this.token = ''; this.clearTopic = this.clearToken = false;
        this.apply(value); this.busy = false; this.notice = 'Notification settings saved.';
      }, error: err => this.fail(err) });
  }

  test() {
    if (this.busy || this.dirty || !this.status?.available || !this.status.enabled ||
      ['pending','sending'].includes(this.status.testStatus)) return;
    this.busy = true; this.notice = this.error = '';
    this.http.patch<NotificationConfig>(this.path,{test:true}).pipe(timeout(8000),takeUntil(this.destroy$))
      .subscribe({next: value => { this.status=value; this.busy=false; }, error:err=>this.fail(err)});
  }

  ngOnDestroy() { this.destroy$.next(); this.destroy$.complete(); }
}
