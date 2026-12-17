import { Component, OnDestroy, OnInit, inject } from '@angular/core';
import { HttpClient } from '@angular/common/http';
import { Subject, takeUntil, timeout } from 'rxjs';
import { translate } from 'src/app/language';

interface BrightnessStatus {
  oledBrightness?: number;
  oledBrightnessSupported?: boolean;
}

@Component({
  selector: 'app-oled-brightness',
  standalone: true,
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

  ngOnInit() {
    this.http.get<BrightnessStatus>('/api/system/controls').pipe(timeout(8000), takeUntil(this.destroy$))
      .subscribe({
        next: status => {
          const value = status.oledBrightness;
          if (status.oledBrightnessSupported && typeof value === 'number' && Number.isInteger(value) && value >= 10 && value <= 100) {
            this.brightness = this.saved = value;
            this.supported = true;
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

  ngOnDestroy() {
    this.destroy$.next();
    this.destroy$.complete();
  }
}
