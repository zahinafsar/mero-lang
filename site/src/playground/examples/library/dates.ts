using today = new Date();
using now = today.toISOString();
console.log("now", now);

using day = new Date("2024-02-29T12:30:00Z");
day.setUTCDate(day.getUTCDate() + 1);
using next = day.toISOString();
console.log("one day later", next);

using start = new Date("2024-01-01T00:00:00Z");
const days = (day.getTime() - start.getTime()) / 86400000;
console.log("days since new year", Math.floor(days));
