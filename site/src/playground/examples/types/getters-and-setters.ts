class Thermostat {
  private degrees = 20;

  get celsius(): number {
    return this.degrees;
  }

  set celsius(value: number) {
    this.degrees = Math.min(30, Math.max(5, value));
  }

  get fahrenheit(): number {
    return this.degrees * 1.8 + 32;
  }
}

using thermostat = new Thermostat();
console.log(thermostat.celsius, thermostat.fahrenheit);
thermostat.celsius = 100;
console.log(thermostat.celsius, thermostat.fahrenheit);
