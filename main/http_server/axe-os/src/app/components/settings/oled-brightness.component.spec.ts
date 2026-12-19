import { OPERATIONS_DEMO } from '../../services/system.service';
import { TestBed } from '@angular/core/testing';
import { provideHttpClient } from '@angular/common/http';
import { HttpTestingController, provideHttpClientTesting } from '@angular/common/http/testing';
import { OledBrightnessComponent } from './oled-brightness.component';

describe('OLED brightness', () => {
  let page: OledBrightnessComponent;
  let http: HttpTestingController;

  beforeEach(() => {
    TestBed.configureTestingModule({
      imports: [OledBrightnessComponent],
      providers: [{provide:OPERATIONS_DEMO,useValue:null},provideHttpClient(), provideHttpClientTesting()]
    });
    const fixture = TestBed.createComponent(OledBrightnessComponent);
    page = fixture.componentInstance;
    http = TestBed.inject(HttpTestingController);
    fixture.detectChanges();
  });

  afterEach(() => http.verify());

  it('loads the persisted value and only sends a brightness command', () => {
    http.expectOne('/api/system/controls').flush({oledBrightness: 35, oledBrightnessSupported: true});
    expect(page.brightness).toBe(35);
    page.save();
    http.expectNone('/api/system/controls');
    page.brightness = 75;
    page.save();
    page.save();
    const req = http.expectOne('/api/system/controls');
    expect(req.request.method).toBe('POST');
    expect(req.request.body).toEqual({oledBrightness: 75});
    req.flush({});
    expect(page.saved).toBe(75);
    expect(page.saving).toBeFalse();
  });

  it('does not send unsupported or invalid settings', () => {
    http.expectOne('/api/system/controls').flush({oledBrightness: 50, oledBrightnessSupported: false});
    page.brightness = 80;
    page.save();
    http.expectNone('/api/system/controls');
    page.supported = true;
    for (const value of [0, 101, 12.5, NaN]) {
      page.brightness = value;
      page.save();
    }
    http.expectNone('/api/system/controls');
  });

  it('keeps at least one carousel page and saves a validated OLED layout independently', () => {
    const studio={pages:1,interval:10,night:0,start:1320,end:420,night_level:15,idle_seconds:0,idle_level:10};
    http.expectOne('/api/system/controls').flush({oledBrightness:35,oledBrightnessSupported:true,oledStudio:studio});
    page.togglePage(0);
    expect(page.studio?.pages).toBe(1);
    page.togglePage(4);
    expect(page.studio?.pages).toBe(17);
    page.studio!.night=1;
    page.studio!.end=1320;
    expect(page.studioValid).toBeFalse();
    page.saveStudio();
    http.expectNone('/api/system/controls');
    page.changeTime('end','07:00');
    page.saveStudio();
    const req=http.expectOne('/api/system/controls');
    expect(req.request.body).toEqual({oledStudio:{...studio,pages:17,night:1}});
    req.flush({});
    expect(page.saving).toBeFalse();
    expect(page.studioSaved).toBe(page.studioJson);
  });

  it('accepts a 32 by 16 bitmap or a reset only', () => {
    http.expectOne('/api/system/controls').flush({oledBrightness:35,oledBrightnessSupported:true});
    page.saveLogo('abcd');
    http.expectNone('/api/system/controls');
    page.saveLogo('a'.repeat(128));
    http.expectOne('/api/system/controls').flush({});
    expect(page.hasLogo).toBeTrue();
    page.saveLogo('');
    http.expectOne('/api/system/controls').flush({});
    expect(page.hasLogo).toBeFalse();
  });

  it('retains the saved value after a rejected write', () => {
    http.expectOne('/api/system/controls').flush({oledBrightness: 35, oledBrightnessSupported: true});
    page.brightness = 90;
    page.save();
    http.expectOne('/api/system/controls').flush({}, {status: 500, statusText: 'Error'});
    expect(page.saved).toBe(35);
    expect(page.saving).toBeFalse();
    expect(page.error).toBeTruthy();
  });
});
