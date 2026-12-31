const arena = createArena();
const outer = setAllocator(arena);
const moment = new Date(Date.UTC(2024, 1, 29, 23, 59, 58, 7));
console.log(moment.getTime(), moment.toISOString(), moment.toUTCString());
console.log(moment.getUTCFullYear(), moment.getUTCMonth(), moment.getUTCDate(), moment.getUTCDay());
console.log(moment.getUTCHours(), moment.getUTCMinutes(), moment.getUTCSeconds(), moment.getUTCMilliseconds());
moment.setUTCDate(31);
console.log(moment.toISOString());
moment.setUTCMonth(12);
console.log(moment.toISOString());
const texts = [
  "2024-01-02", "2024-01", "2024", "2024-01-02T03:04:05Z", "2024-01-02T03:04:05.678Z", "2024-01-02T03:04:05+05:30",
  "2024-13-01", "2024-01-02T25:00:00Z", "nonsense", "+012024-01-01T00:00:00Z", "-000001-01-01T00:00:00Z",
];
for (const text of texts) {
  console.log(text, Date.parse(text));
}
const local = new Date(2024, 6, 4, 12, 30);
console.log(local.getFullYear(), local.getMonth(), local.getDate(), local.getDay(), local.getHours(), local.getMinutes());
console.log(local.getTime() === new Date("2024-07-04T12:30:00").getTime());
for (const time of [0, -1, 951782400000, 4107542400000, -62198755200000, 8.64e15, -8.64e15]) {
  console.log(new Date(time).toISOString(), new Date(time).getUTCDay());
}
const broken = new Date(NaN);
console.log(broken.getTime(), broken.getFullYear(), broken.toString(), broken.toJSON());
console.log(Date.now() > 1700000000000, new Date().getTime() >= 1700000000000, new Date(99, 0).getFullYear());
setAllocator(outer);
free(arena);
