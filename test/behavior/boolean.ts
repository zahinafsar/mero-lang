let yes = true;
let no: boolean = false;
console.log(yes, no, !yes, !no, !!yes);
console.log(yes && no, yes || no, no || no, yes && yes);
console.log(yes === no, yes !== no);
yes = no;
console.log(yes);
