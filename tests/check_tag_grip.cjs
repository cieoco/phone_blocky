// Execute the translated example using a fake clock, limit switch and M1.
module.exports = function checkGrip(prog, assert) {
  const funcs = [0, 0], vars = new Map();
  let time = 0, limit = 1, drive = 0, starts = 0;
  function value(e) {
    switch (e.command) {
      case 'math_number': return Number(e.number);
      case 'blockly_func_get': return funcs[e.idx];
      case 'variable_get': return vars.get(e.variableName);
      case 'digitalRead': return limit;
      case 'arduino_millis': return time;
      case 'math_arithmetic': assert.equal(e.operator,'MINUS'); return value(e.left)-value(e.right);
      case 'logic_compare':
        if (e.operator==='EQ') return value(e.left)===value(e.right);
        assert.equal(e.operator,'GTE'); return value(e.left)>=value(e.right);
      default: assert.fail('unknown expression '+e.command);
    }
  }
  function exec(commands) {
    for (const c of commands) {
      switch (c.command || c.cmd) {
        case 'blockly_func_declare': case 'pinMode': break;
        case 'blockly_func_set': funcs[c.idx]=value(c.value); break;
        case 'variable_set': vars.set(c.variableName,value(c.value)); break;
        case 'if': exec(value(c.condition)?c.then:c.else); break;
        case 'stop': drive=0; break;
        case 'pwm': if (!drive) ++starts; drive=c.duty; break;
        default: assert.fail('unknown command '+(c.command || c.cmd));
      }
    }
  }
  exec(prog.setup);
  funcs[0]=1; exec(prog.loop); assert.equal(starts,0); // held request at boot
  funcs[0]=0; exec(prog.loop); funcs[0]=1; exec(prog.loop);
  assert.equal(starts,1); assert.equal(funcs[1],0);
  limit=0; exec(prog.loop); assert.equal(funcs[1],1); assert.equal(drive,0);
  limit=1; exec(prog.loop); assert.equal(starts,1); // held/repeated request
  funcs[0]=0; exec(prog.loop); assert.equal(funcs[1],0);
  funcs[0]=1; exec(prog.loop); time=1500; exec(prog.loop);
  assert.equal(drive,0); assert.equal(funcs[1],0); assert.equal(starts,2);
  time=3000; exec(prog.loop); assert.equal(starts,2);
};
