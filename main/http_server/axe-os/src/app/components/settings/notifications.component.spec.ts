import { TestBed, fakeAsync, tick } from '@angular/core/testing';
import { provideHttpClient } from '@angular/common/http';
import { HttpTestingController, provideHttpClientTesting } from '@angular/common/http/testing';
import { NotificationsComponent, NotificationConfig } from './notifications.component';

describe('NotificationsComponent', () => {
  const config: NotificationConfig = {
    available:true, enabled:true, french:true, allowHttp:false, url:'https://ntfy.sh',
    hasTopic:true, hasToken:true, events:1, duration:60, asicTemp:65, vrTemp:85,
    errorPercent:2, hashPercent:75, powerW:27, pending:0, delivery:'idle',
    testStatus:'idle', httpCode:0, clockReady:true, connected:true,
  };
  let http: HttpTestingController;

  beforeEach(() => {
    TestBed.configureTestingModule({
      imports:[NotificationsComponent],
      providers:[provideHttpClient(), provideHttpClientTesting()],
    });
    http=TestBed.inject(HttpTestingController);
  });

  afterEach(() => http.verify({ignoreCancelled:true}));

  it('saves selected events without reading or resending stored credentials', fakeAsync(() => {
    const fixture=TestBed.createComponent(NotificationsComponent);
    fixture.detectChanges();
    tick(0);
    const c=fixture.componentInstance;
    http.expectOne(c.path).flush(config);
    c.toggle(1,true);
    c.save();
    const req=http.expectOne(c.path);
    expect(req.request.method).toBe('PATCH');
    expect(req.request.body.events).toBe(3);
    expect(req.request.body.topic).toBeUndefined();
    expect(req.request.body.token).toBeUndefined();
    req.flush({...config,events:3});
    expect(c.dirty).toBeFalse();
    c.test();
    const test=http.expectOne(c.path);
    expect(test.request.body).toEqual({test:true});
    test.flush({...config,events:3,testStatus:'pending'});
    expect(c.status?.testStatus).toBe('pending');
    fixture.destroy();
  }));

  it('requires a new topic after a server change and rejects HTTP tokens', fakeAsync(() => {
    const fixture=TestBed.createComponent(NotificationsComponent);
    fixture.detectChanges();
    tick(0);
    const c=fixture.componentInstance;
    http.expectOne(c.path).flush(config);
    c.form!.url='https://ntfy.example.org';
    expect(c.valid).toBeFalse();
    c.topic='private-topic';
    expect(c.valid).toBeTrue();
    c.form!.url='http://ntfy.example.org';
    c.form!.allowHttp=true;
    c.token='tk_secret';
    expect(c.valid).toBeFalse();
    fixture.destroy();
  }));
});
