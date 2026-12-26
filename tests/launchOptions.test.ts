// SPDX-License-Identifier: Apache-2.0
// node --test tests/launchOptions.test.ts
import assert from "node:assert/strict";
import { test } from "node:test";

import { addWrapper, dropDlo, hasDlo, hasWrapper, removeWrapper } from "../src/launchOptions.ts";

const W = "/home/armada/.local/share/decky-zerofg-vk/zerofg-launch";
const A = "/usr/libexec/armada/armada-game-launch";

const cases: [string, string][] = [
  ["", `${W} %command%`],
  [`${A} %command%`, `${W} ${A} %command%`],
  [`"${A}" %command%`, `${W} "${A}" %command%`],
  [`FOO=1 ${A} %command% -windowed`, `FOO=1 ${W} ${A} %command% -windowed`],
  ["FOO=1 %command%", `FOO=1 ${W} %command%`],
  ["-novid", `${W} %command% -novid`],
  [`~/lsfg ${A} %command%`, `~/lsfg ${W} ${A} %command%`],
  [`bash -c "exec %command%"`, `bash -c "exec ${W} %command%"`],
];

test("the wrapper goes in front of the command, once, and comes out again", () => {
  for (const [before, after] of cases) {
    assert.equal(addWrapper(before, W), after);
    assert.equal(addWrapper(after, W), after);
    assert.ok(hasWrapper(after) && !hasWrapper(before));
    assert.equal(removeWrapper(after), before === "-novid" ? "%command% -novid" : before);
  }
});

test("a path that needs quotes", () => {
  const quoted = `'/home/a b/.local/share/decky-zerofg-vk/zerofg-launch'`;
  const after = addWrapper(`${A} %command%`, quoted) as string;
  assert.equal(after, `${quoted} ${A} %command%`);
  assert.equal(removeWrapper(after), `${A} %command%`);
  assert.equal(removeWrapper(`"${W}" %command%`), "");
});

test("what another plugin left behind goes too, and nothing else", () => {
  const dlo = "~/.dlo/run %command%";
  assert.equal(addWrapper(dlo, W), `~/.dlo/run ${W} %command%`);
  assert.equal(removeWrapper(addWrapper(dlo, W) as string), dlo);
  assert.ok(hasDlo(dlo) && hasDlo("/home/deck/.dlo/run %command%"));
  assert.equal(dropDlo(dlo), "");
  assert.equal(dropDlo("/home/deck/.dlo/run %command%"), "");
  assert.equal(dropDlo("FOO=1 ~/.dlo/run mangohud %command% -novid"), "FOO=1 mangohud %command% -novid");
  for (const other of ["", "-novid", "~/lsfg %command%", "FOO=~/.dlo/run", "~/.dlo/runner %command%", `${W} %command%`]) {
    assert.ok(!hasDlo(other));
    assert.equal(dropDlo(other), other);
  }
});

test("options it cannot change safely are left alone", () => {
  assert.equal(addWrapper(`"%command%"`, W), null);
  assert.equal(removeWrapper(`FOO=1 ${A} %command%`), `FOO=1 ${A} %command%`);
});
