// Hands every block of the microphone to the page with the clock time it belongs to.
registerProcessor("ghs-capture", class extends AudioWorkletProcessor {
  process(inputs) {
    const i = inputs[0];
    if (i && i.length) this.port.postMessage({ frame: currentFrame, data: i.map((c) => c.slice()) });
    return true;
  }
});
