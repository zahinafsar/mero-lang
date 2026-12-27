interface Mixed { small: number8; flag: boolean; big: number64; wide: number; tiny: unumber8; text: string }
using mixed: Mixed = { small: -5, flag: true, big: 9007199254740991, wide: 0.5, tiny: 255, text: "t" };
mixed.small -= 3;
mixed.tiny = 200;
mixed.big -= 1;
console.log(mixed.small, mixed.flag, mixed.big, mixed.wide, mixed.tiny, mixed.text);
