import { qsort, snprintf, strlen, gmtime_r, timegm, tm, abs, getenv, toupper, strtol } from "c:c";

declare module "c:c" {
  interface tm {
    tm_sec: number32;
    tm_min: number32;
    tm_hour: number32;
    tm_mday: number32;
    tm_mon: number32;
    tm_year: number32;
    tm_wday: number32;
    tm_yday: number32;
    tm_isdst: number32;
    tm_gmtoff: CLong;
    tm_zone: CString | null;
  }
  function qsort(
    base: Pointer<void>,
    count: CSize,
    size: CSize,
    compare: (left: Pointer<void>, right: Pointer<void>) => number32,
  ): void;
  function snprintf(target: CString, size: CSize, format: CString, ...values: CValue[]): number32;
  function strlen(text: CString): CSize;
  function gmtime_r(clock: Pointer<number64>, result: Pointer<tm>): Pointer<tm>;
  function timegm(time: Pointer<tm>): number64;
  function abs(value: number32): number32;
  function toupper(value: number32): number32;
  function getenv(name: CString): CString | null;
  function strtol(text: CString, end: Pointer<CString | null> | null, base: number32): CLong;
}

const list: number32[] = [5, -3, 9, 0];
qsort(list, 4, 4, (left, right) => left.cast<number32>().value - right.cast<number32>().value);
console.log(list.join(","));
free(list);

using buffer = new Pointer<unumber8>(64);
const small: number8 = -5;
const single: float32 = 1.5;
const written = snprintf(buffer, 64, "%d %s %.2f %d %.1f %d %lld", 42, "text", 3.14159, small, single, true, 5000000000);
using shown = String(buffer);
console.log(written, shown, strlen(buffer), strlen("héllo"));

using clock = new Pointer<number64>();
clock.value = 86400;
using time = new Pointer<tm>(2);
gmtime_r(clock, time);
console.log(time.value.tm_year, time.value.tm_mon, time.value.tm_mday, time.value.tm_yday);
time.value.tm_mday += 1;
time[1] = time.value;
time[1].tm_hour++;
console.log(timegm(time), timegm(time.offset(1)));
const label = time.value.tm_zone;
if (label !== null) {
  using zone = String(label);
  console.log(zone.length);
}
console.log(getenv("NOT_SET_AT_ALL") === null, abs(-7), toupper(97), strtol("ff", null, 16));
using word = buffer.text(2);
console.log(word, buffer.view(3)[1], buffer.address !== 0);
const copy = CString("kept");
copy.value = 75;
using again = String(copy);
console.log(again, strlen(copy));
free(copy);

function byValue(left: Pointer<void>, right: Pointer<void>): number32 {
  const first = left.cast<number>().value;
  const second = right.cast<number>().value;
  if (first < second) {
    return -1;
  }
  return number32(first > second);
}
const values = [2.5, -1, 8, 0.5];
qsort(values, 4, 8, byValue);
console.log(values.join(" "));
free(values);

class Point {
  constructor(public x: number) {}
}
using point = new Point(4);
console.log(point.x);
