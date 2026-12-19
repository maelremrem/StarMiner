import { alertEvent, healthWarnings, liveAlerts } from './miner-alerts';

describe('Live device alerts', () => {
  it('handles absent fields and cleared alerts', () => {
    expect(liveAlerts({})).toEqual([]);
    expect(liveAlerts({healthFlags:0,recovery:false})).toEqual([]);
    expect(liveAlerts({healthFlags:32})).toEqual([]);
  });

  it('matches each warning bit to its journal label and combines active faults', () => {
    const labels=['fan_low','supply_unstable','low_hashrate','temperature_high','sensor_invalid'];
    labels.forEach((key,i)=>expect(healthWarnings(1<<i)).toEqual([alertEvent(key)!]));
    expect(new Set(healthWarnings(31)).size).toBe(5);
    expect(liveAlerts({healthFlags:3,overheat_mode:1,recovery:true,power_fault:'fault'}).length).toBe(5);
    expect(alertEvent('validated')).toBeUndefined();
    expect(alertEvent('constructor')).toBeUndefined();
  });
});
