import { translate } from 'src/app/language';

const warnings = [
  ['fan_low', 'Check fan speed'],
  ['supply_unstable', 'Unstable supply voltage'],
  ['low_hashrate', 'Low hashrate'],
  ['temperature_high', 'Temperature warning'],
  ['sensor_invalid', 'Invalid temperature reading']
] as const;

const events: Record<string, string> = {
  ...Object.fromEntries(warnings),
  crash_recovery: 'Recovery mode',
  watchdog_pause: 'Watchdog paused mining',
  health_clear: 'Warnings cleared',
  monitor_idle: 'Monitoring idle',
  backup_failed: 'Backup failed',
  save_failed: 'Unable to save settings'
};

export function healthWarnings(flags = 0): string[] {
  return warnings.filter((_, index) => flags & (1 << index)).map(([, label]) => translate(label));
}

export function alertEvent(name: string): string | undefined {
  return Object.prototype.hasOwnProperty.call(events, name) ? translate(events[name]) : undefined;
}

export function liveAlerts(info: {
  healthFlags?: number; recovery?: boolean; hardware_fault?: unknown;
  power_fault?: unknown; overheat_mode?: number;
}): string[] {
  const result: string[] = [];
  if (info.recovery) result.push(translate('Recovery mode'));
  if (info.hardware_fault) result.push(translate('Hardware fault'));
  if (info.power_fault) result.push(translate('Power fault'));
  if (info.overheat_mode) result.push(translate('Overheating'));
  return result.concat(healthWarnings(info.healthFlags));
}
