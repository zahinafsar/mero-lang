enum Light {
  Red,
  Yellow,
  Green,
}

function action(light: Light): string {
  switch (light) {
    case Light.Red:
    case Light.Yellow:
      return "stop";
    case Light.Green:
      return "go";
  }
}

console.log(action(Light.Yellow), action(Light.Green));

let countdown = 3;
while (countdown > 0) {
  console.log(countdown);
  countdown--;
}

do {
  console.log("runs once");
} while (countdown > 0);

rows: for (let row = 1; row <= 3; row++) {
  for (let column = 1; column <= 3; column++) {
    if (column > row) {
      continue rows;
    }
    console.log("row", row, "column", column);
  }
}
