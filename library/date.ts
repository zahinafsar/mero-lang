declare function currentTime(): number;
declare function zoneOffset(time: number): number;
declare function zoneOffsetOfLocal(time: number): number;
declare function floor(value: number): number;
declare function trunc(value: number): number;
declare function abs(value: number): number;

const dayLength = 86400000;
const limit = 8640000000000000;
const dayNames = ["Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"];
const monthNames = ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"];

function daysOf(year: number, month: number): number {
  const years = year + floor(month / 12);
  const months = month - floor(month / 12) * 12;
  let shifted = years;
  if (months < 2) {
    shifted--;
  }
  const era = floor(shifted / 400);
  const yearOfEra = shifted - era * 400;
  const monthOfYear = (months + 10) % 12;
  const dayOfYear = floor((153 * monthOfYear + 2) / 5);
  return era * 146097 + yearOfEra * 365 + floor(yearOfEra / 4) - floor(yearOfEra / 100) + dayOfYear - 719468;
}

function makeTime(
  year: number,
  month: number,
  day: number,
  hours: number,
  minutes: number,
  seconds: number,
  milliseconds: number,
): number {
  const days = daysOf(trunc(year), trunc(month)) + trunc(day) - 1;
  return days * dayLength + trunc(hours) * 3600000 + trunc(minutes) * 60000 + trunc(seconds) * 1000 + trunc(milliseconds);
}

function clip(time: number): number {
  if (!(abs(time) <= limit)) {
    return NaN;
  }
  return trunc(time) + 0;
}

function toUtc(local: number): number {
  if (!(abs(local) <= limit + dayLength)) {
    return NaN;
  }
  return local - zoneOffsetOfLocal(local);
}

function toLocal(time: number): number {
  if (time !== time) {
    return time;
  }
  return time + zoneOffset(time);
}

class Parts {
  year: number;
  month: number;
  day: number;
  weekday: number;
  hours: number;
  minutes: number;
  seconds: number;
  milliseconds: number;

  constructor(time: number) {
    const days = floor(time / dayLength);
    const rest = time - days * dayLength;
    const shifted = days + 719468;
    const era = floor(shifted / 146097);
    const dayOfEra = shifted - era * 146097;
    const yearOfEra = floor(
      (dayOfEra - floor(dayOfEra / 1460) + floor(dayOfEra / 36524) - floor(dayOfEra / 146096)) / 365,
    );
    const dayOfYear = dayOfEra - (365 * yearOfEra + floor(yearOfEra / 4) - floor(yearOfEra / 100));
    const monthOfYear = floor((5 * dayOfYear + 2) / 153);
    this.day = dayOfYear - floor((153 * monthOfYear + 2) / 5) + 1;
    this.month = (monthOfYear + 2) % 12;
    this.year = yearOfEra + era * 400;
    if (this.month < 2) {
      this.year++;
    }
    this.weekday = days + 4 - floor((days + 4) / 7) * 7;
    this.hours = floor(rest / 3600000);
    this.minutes = floor(rest / 60000) % 60;
    this.seconds = floor(rest / 1000) % 60;
    this.milliseconds = rest % 1000;
  }
}

function pad(value: number, width: number): string {
  let digits = `${value}`;
  while (digits.length < width) {
    const longer = `0${digits}`;
    free(digits);
    digits = longer;
  }
  return digits;
}

class TextReader {
  private text: string;
  position: number = 0;

  constructor(text: string) {
    this.text = text;
  }

  get isDone(): boolean {
    return this.position >= this.text.length;
  }

  accept(letter: string): boolean {
    if (this.position < this.text.length && this.text[this.position] === letter) {
      this.position++;
      return true;
    }
    return false;
  }

  digits(count: number): number {
    if (this.position + count > this.text.length) {
      return NaN;
    }
    let value = 0;
    for (let index = 0; index < count; index++) {
      const code = this.text.charCodeAt(this.position + index);
      if (code < 48 || code > 57) {
        return NaN;
      }
      value = value * 10 + (code - 48);
    }
    this.position += count;
    return value;
  }

  fraction(): number {
    let value = 0;
    let scale = 100;
    let count = 0;
    while (this.position < this.text.length) {
      const code = this.text.charCodeAt(this.position);
      if (code < 48 || code > 57) {
        break;
      }
      value += (code - 48) * floor(scale);
      scale = scale / 10;
      count++;
      this.position++;
    }
    if (count === 0) {
      return NaN;
    }
    return value;
  }
}

function parseTime(text: string): number {
  using reader = new TextReader(text);
  let year = 0;
  if (reader.accept("+")) {
    year = reader.digits(6);
  } else if (reader.accept("-")) {
    year = -reader.digits(6);
    if (year === 0) {
      return NaN;
    }
  } else {
    year = reader.digits(4);
  }
  let month = 1;
  let day = 1;
  if (reader.accept("-")) {
    month = reader.digits(2);
    if (reader.accept("-")) {
      day = reader.digits(2);
    }
  }
  if (!(month >= 1 && month <= 12 && day >= 1 && day <= 31)) {
    return NaN;
  }
  if (reader.isDone) {
    return clip(makeTime(year, month - 1, day, 0, 0, 0, 0));
  }
  if (!reader.accept("T") && !reader.accept("t") && !reader.accept(" ")) {
    return NaN;
  }
  const hours = reader.digits(2);
  if (!reader.accept(":")) {
    return NaN;
  }
  const minutes = reader.digits(2);
  let seconds = 0;
  let milliseconds = 0;
  if (reader.accept(":")) {
    seconds = reader.digits(2);
    if (reader.accept(".")) {
      milliseconds = reader.fraction();
    }
  }
  const isMidnight = hours === 24 && minutes === 0 && seconds === 0 && milliseconds === 0;
  if (!((hours <= 23 || isMidnight) && minutes <= 59 && seconds <= 59)) {
    return NaN;
  }
  const time = makeTime(year, month - 1, day, hours, minutes, seconds, milliseconds);
  if (reader.isDone) {
    return clip(toUtc(time));
  }
  if (reader.accept("Z") || reader.accept("z")) {
    if (reader.isDone) {
      return clip(time);
    }
    return NaN;
  }
  let direction = 1;
  if (reader.accept("-")) {
    direction = -1;
  } else if (!reader.accept("+")) {
    return NaN;
  }
  const zoneHours = reader.digits(2);
  if (!reader.accept(":")) {
    return NaN;
  }
  const zoneMinutes = reader.digits(2);
  if (!reader.isDone || !(zoneHours <= 23 && zoneMinutes <= 59)) {
    return NaN;
  }
  return clip(time - direction * (zoneHours * 60 + zoneMinutes) * 60000);
}

export class Date {
  private time: number;

  constructor(
    value: number | string | undefined = undefined,
    month: number | undefined = undefined,
    day: number = 1,
    hours: number = 0,
    minutes: number = 0,
    seconds: number = 0,
    milliseconds: number = 0,
  ) {
    if (value === undefined) {
      this.time = currentTime();
    } else if (typeof value === "string") {
      this.time = parseTime(value);
    } else if (month === undefined) {
      this.time = clip(value);
    } else {
      this.time = clip(toUtc(makeTime(fullYear(value), month, day, hours, minutes, seconds, milliseconds)));
    }
  }

  static now(): number {
    return currentTime();
  }

  static parse(text: string): number {
    return parseTime(text);
  }

  static UTC(
    year: number,
    month: number = 0,
    day: number = 1,
    hours: number = 0,
    minutes: number = 0,
    seconds: number = 0,
    milliseconds: number = 0,
  ): number {
    return clip(makeTime(fullYear(year), month, day, hours, minutes, seconds, milliseconds));
  }

  getTime(): number {
    return this.time;
  }

  valueOf(): number {
    return this.time;
  }

  setTime(time: number): number {
    this.time = clip(time);
    return this.time;
  }

  getTimezoneOffset(): number {
    if (this.time !== this.time) {
      return NaN;
    }
    return 0 - zoneOffset(this.time) / 60000;
  }

  getFullYear(): number {
    if (this.time !== this.time) {
      return NaN;
    }
    using parts = new Parts(toLocal(this.time));
    return parts.year;
  }

  setFullYear(value: number): number {
    using parts = new Parts(toLocal(this.time));
    this.time = clip(toUtc(makeTime(value, parts.month, parts.day, parts.hours, parts.minutes, parts.seconds, parts.milliseconds)));
    return this.time;
  }

  getMonth(): number {
    if (this.time !== this.time) {
      return NaN;
    }
    using parts = new Parts(toLocal(this.time));
    return parts.month;
  }

  setMonth(value: number): number {
    using parts = new Parts(toLocal(this.time));
    this.time = clip(toUtc(makeTime(parts.year, value, parts.day, parts.hours, parts.minutes, parts.seconds, parts.milliseconds)));
    return this.time;
  }

  getDate(): number {
    if (this.time !== this.time) {
      return NaN;
    }
    using parts = new Parts(toLocal(this.time));
    return parts.day;
  }

  setDate(value: number): number {
    using parts = new Parts(toLocal(this.time));
    this.time = clip(toUtc(makeTime(parts.year, parts.month, value, parts.hours, parts.minutes, parts.seconds, parts.milliseconds)));
    return this.time;
  }

  getDay(): number {
    if (this.time !== this.time) {
      return NaN;
    }
    using parts = new Parts(toLocal(this.time));
    return parts.weekday;
  }

  getHours(): number {
    if (this.time !== this.time) {
      return NaN;
    }
    using parts = new Parts(toLocal(this.time));
    return parts.hours;
  }

  setHours(value: number): number {
    using parts = new Parts(toLocal(this.time));
    this.time = clip(toUtc(makeTime(parts.year, parts.month, parts.day, value, parts.minutes, parts.seconds, parts.milliseconds)));
    return this.time;
  }

  getMinutes(): number {
    if (this.time !== this.time) {
      return NaN;
    }
    using parts = new Parts(toLocal(this.time));
    return parts.minutes;
  }

  setMinutes(value: number): number {
    using parts = new Parts(toLocal(this.time));
    this.time = clip(toUtc(makeTime(parts.year, parts.month, parts.day, parts.hours, value, parts.seconds, parts.milliseconds)));
    return this.time;
  }

  getSeconds(): number {
    if (this.time !== this.time) {
      return NaN;
    }
    using parts = new Parts(toLocal(this.time));
    return parts.seconds;
  }

  setSeconds(value: number): number {
    using parts = new Parts(toLocal(this.time));
    this.time = clip(toUtc(makeTime(parts.year, parts.month, parts.day, parts.hours, parts.minutes, value, parts.milliseconds)));
    return this.time;
  }

  getMilliseconds(): number {
    if (this.time !== this.time) {
      return NaN;
    }
    using parts = new Parts(toLocal(this.time));
    return parts.milliseconds;
  }

  setMilliseconds(value: number): number {
    using parts = new Parts(toLocal(this.time));
    this.time = clip(toUtc(makeTime(parts.year, parts.month, parts.day, parts.hours, parts.minutes, parts.seconds, value)));
    return this.time;
  }

  getUTCFullYear(): number {
    if (this.time !== this.time) {
      return NaN;
    }
    using parts = new Parts(this.time);
    return parts.year;
  }

  setUTCFullYear(value: number): number {
    using parts = new Parts(this.time);
    this.time = clip(makeTime(value, parts.month, parts.day, parts.hours, parts.minutes, parts.seconds, parts.milliseconds));
    return this.time;
  }

  getUTCMonth(): number {
    if (this.time !== this.time) {
      return NaN;
    }
    using parts = new Parts(this.time);
    return parts.month;
  }

  setUTCMonth(value: number): number {
    using parts = new Parts(this.time);
    this.time = clip(makeTime(parts.year, value, parts.day, parts.hours, parts.minutes, parts.seconds, parts.milliseconds));
    return this.time;
  }

  getUTCDate(): number {
    if (this.time !== this.time) {
      return NaN;
    }
    using parts = new Parts(this.time);
    return parts.day;
  }

  setUTCDate(value: number): number {
    using parts = new Parts(this.time);
    this.time = clip(makeTime(parts.year, parts.month, value, parts.hours, parts.minutes, parts.seconds, parts.milliseconds));
    return this.time;
  }

  getUTCDay(): number {
    if (this.time !== this.time) {
      return NaN;
    }
    using parts = new Parts(this.time);
    return parts.weekday;
  }

  getUTCHours(): number {
    if (this.time !== this.time) {
      return NaN;
    }
    using parts = new Parts(this.time);
    return parts.hours;
  }

  setUTCHours(value: number): number {
    using parts = new Parts(this.time);
    this.time = clip(makeTime(parts.year, parts.month, parts.day, value, parts.minutes, parts.seconds, parts.milliseconds));
    return this.time;
  }

  getUTCMinutes(): number {
    if (this.time !== this.time) {
      return NaN;
    }
    using parts = new Parts(this.time);
    return parts.minutes;
  }

  setUTCMinutes(value: number): number {
    using parts = new Parts(this.time);
    this.time = clip(makeTime(parts.year, parts.month, parts.day, parts.hours, value, parts.seconds, parts.milliseconds));
    return this.time;
  }

  getUTCSeconds(): number {
    if (this.time !== this.time) {
      return NaN;
    }
    using parts = new Parts(this.time);
    return parts.seconds;
  }

  setUTCSeconds(value: number): number {
    using parts = new Parts(this.time);
    this.time = clip(makeTime(parts.year, parts.month, parts.day, parts.hours, parts.minutes, value, parts.milliseconds));
    return this.time;
  }

  getUTCMilliseconds(): number {
    if (this.time !== this.time) {
      return NaN;
    }
    using parts = new Parts(this.time);
    return parts.milliseconds;
  }

  setUTCMilliseconds(value: number): number {
    using parts = new Parts(this.time);
    this.time = clip(makeTime(parts.year, parts.month, parts.day, parts.hours, parts.minutes, parts.seconds, value));
    return this.time;
  }

  toISOString(): string {
    if (this.time !== this.time) {
      throw new Error("this date is not valid");
    }
    using parts = new Parts(this.time);
    let sign = "";
    let width = 4;
    if (parts.year < 0) {
      sign = "-";
      width = 6;
    } else if (parts.year > 9999) {
      sign = "+";
      width = 6;
    }
    return `${sign}${pad(abs(parts.year), width)}-${pad(parts.month + 1, 2)}-${pad(parts.day, 2)}T${pad(parts.hours, 2)}:${pad(parts.minutes, 2)}:${pad(parts.seconds, 2)}.${pad(parts.milliseconds, 3)}Z`;
  }

  toJSON(): string | null {
    if (this.time !== this.time) {
      return null;
    }
    return this.toISOString();
  }

  toDateString(): string {
    if (this.time !== this.time) {
      return String("Invalid Date");
    }
    using parts = new Parts(toLocal(this.time));
    return `${dayNames[parts.weekday]} ${monthNames[parts.month]} ${pad(parts.day, 2)} ${yearText(parts.year)}`;
  }

  toTimeString(): string {
    if (this.time !== this.time) {
      return String("Invalid Date");
    }
    const offset = zoneOffset(this.time) / 60000;
    using parts = new Parts(toLocal(this.time));
    let sign = "+";
    if (offset < 0) {
      sign = "-";
    }
    const size = abs(offset);
    return `${pad(parts.hours, 2)}:${pad(parts.minutes, 2)}:${pad(parts.seconds, 2)} GMT${sign}${pad(floor(size / 60), 2)}${pad(floor(size % 60), 2)}`;
  }

  toString(): string {
    if (this.time !== this.time) {
      return String("Invalid Date");
    }
    return `${this.toDateString()} ${this.toTimeString()}`;
  }

  toUTCString(): string {
    if (this.time !== this.time) {
      return String("Invalid Date");
    }
    using parts = new Parts(this.time);
    return `${dayNames[parts.weekday]}, ${pad(parts.day, 2)} ${monthNames[parts.month]} ${yearText(parts.year)} ${pad(parts.hours, 2)}:${pad(parts.minutes, 2)}:${pad(parts.seconds, 2)} GMT`;
  }
}

function yearText(year: number): string {
  if (year < 0) {
    return `-${pad(-year, 6)}`;
  }
  return pad(year, 4);
}

function fullYear(year: number): number {
  const whole = trunc(year);
  if (whole >= 0 && whole <= 99) {
    return 1900 + whole;
  }
  return whole;
}
