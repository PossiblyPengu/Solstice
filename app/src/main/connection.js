'use strict';

// Testing the saved PC before a stream: the same two checks the library and
// the stats card already use - a short-timeout probe of the host's control
// port and a TCP handshake time in milliseconds. The answer is plain enough
// to show as-is: online or not, how fast the handshake was, and the next thing
// to check when nothing answers.

function checkConnection({ address, probe, rtt }) {
  return Promise.all([
    Promise.resolve(probe(address, 1500)),
    rtt ? Promise.resolve(rtt(address, 800)) : Promise.resolve(null),
  ]).then(([online, ms]) => {
    const answered = online === true || ms !== null;
    if (answered) {
      return {
        ok: true,
        online: true,
        address,
        ms: ms === null || ms === undefined ? null : ms,
        message: ms === null || ms === undefined
          ? 'The host\'s control port answers, but the handshake time could not be measured.'
          : `The host's control port answers. Handshake took ${ms} ms.`,
      };
    }
    return {
      ok: false,
      online: false,
      address,
      ms: null,
      message: `No answer from ${address}. Check that the host engine is running on the PC, that the firewall allows it, and that the address is right.`,
    };
  });
}

module.exports = { checkConnection };
