// Vérifie les fonctions réellement utilisées par l'onglet QML sans lancer l'interface.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const path = require('node:path');

const qml = fs.readFileSync(path.join(__dirname, '../src/qml/TabSizing.qml'), 'utf8');
function qmlFunction(name) {
  const match = qml.match(new RegExp(`    function ${name}\\([^\\n]*\\) \\{[\\s\\S]*?\\n    \\}`));
  assert.ok(match, `Fonction QML introuvable : ${name}`);
  return match[0];
}
const context = {};
vm.runInNewContext(qmlFunction('monthlyFromAnnual') + '\n' + qmlFunction('sumMonths'), context);

for (const annual of [0, 1, 4000, 4500, 4000.12, 1000.1234, 0.000001]) {
  const months = context.monthlyFromAnnual(annual);
  assert.equal(months.length, 12);
  assert.equal(context.sumMonths(months), annual);
  assert.ok(months.every(n => n >= 0));
  assert.ok(Math.max(...months) - Math.min(...months) <= 0.010000000001);
}
assert.deepEqual(Array.from(context.monthlyFromAnnual(4000)),
  [333.34, 333.34, 333.34, 333.34, 333.33, 333.33, 333.33, 333.33, 333.33, 333.33, 333.33, 333.33]);
assert.equal(context.sumMonths(Array(12).fill(4000 / 12)), 4000);
assert.equal(context.sumMonths([0.1, 0.2, ...Array(10).fill(0)]), 0.3);
console.log('Répartition mensuelle : tests OK');
