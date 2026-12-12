'use strict';

// AudioWorkletGlobalScope does not provide window.atob on all supported hosts.
(() => {
  const alphabet = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';
  const values = new Uint8Array(128);
  for (let i = 0; i < alphabet.length; ++i) values[alphabet.charCodeAt(i)] = i;

  function decodePcm(encoded) {
    const padding = encoded.endsWith('==') ? 2 : Number(encoded.endsWith('='));
    const bytes = new Uint8Array(encoded.length / 4 * 3 - padding);
    let offset = 0;
    for (let i = 0; i < encoded.length; i += 4) {
      const bits = (values[encoded.charCodeAt(i)] << 18) |
        (values[encoded.charCodeAt(i + 1)] << 12) |
        (values[encoded.charCodeAt(i + 2)] << 6) | values[encoded.charCodeAt(i + 3)];
      bytes[offset++] = bits >> 16;
      if (offset < bytes.length) bytes[offset++] = bits >> 8;
      if (offset < bytes.length) bytes[offset++] = bits;
    }
    return fieldDecodePcm(bytes,'log8');
  }

  const programs = new Map();
  const extras=[...(globalThis.FieldThrashBankData??[]),...(globalThis.FieldDemonBankData??[])];
  const overrides=new Set(extras.map(([program])=>program));
  const rows=globalThis.FieldRecordedBankData.filter(([program])=>!overrides.has(program)).concat(extras);
  for (const [program, rootNote, encoded, gain, release] of rows) {
    if (!programs.has(program)) programs.set(program, new Map());
    const roots=programs.get(program);
    if (!roots.has(rootNote)) roots.set(rootNote, []);
    roots.get(rootNote).push({
      pcm: decodePcm(encoded), rootNote, sampleRate: 22050,
      gain: gain??(program === 34 ? 0.09 : 0.075), release
    });
  }

  const staccato = programs.get(-29);
  const staccatoLimit = staccato ? Math.max(...staccato.keys()) + 2 : 0;
  globalThis.FieldRecordedBank = {
    programs:[...programs.keys()].filter(program=>program>=0),
    select(program, midiNote, short=false, hit=0) {
      const roots = short&&program===29&&midiNote<=staccatoLimit ? staccato : programs.get(program);
      if (!roots) return null;
      let nearest=null,distance=Infinity;
      for (const [root, takes] of roots) {
        const offset=Math.abs(root-midiNote);
        if(offset<distance){nearest=takes;distance=offset;}
        if(offset===0)break;
      }
      return nearest[hit%nearest.length];
    }
  };
})();
