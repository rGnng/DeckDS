// Playback of local audio files and interface sound effects.

class DeckAudioEngine {
  constructor() {
    this.ctx = null;
    this.isPlaying = false;
    this.currentTime = 0;
    this.duration = 0;
    this.track = null;
    this.volume = 0.76;

    this.audioEl = null;
    this.mediaSource = null;

    this.masterGain = null;
    this.analyserMain = null;
    this.analyserL = null;
    this.analyserR = null;

    this.fftData = new Uint8Array(512);
    this.waveData = new Uint8Array(512);
    this.leftBuf = new Float32Array(256);
    this.rightBuf = new Float32Array(256);
  }

  ensureContext() {
    if (this.ctx) {
      if (this.ctx.state === 'suspended') this.ctx.resume();
      return;
    }

    const AudioCtx = window.AudioContext || window.webkitAudioContext;
    this.ctx = new AudioCtx();


    // Pre-fader unity-gain source bus so VU & Spectrum always meter the audio file itself (independent of volume/mute)
    this.sourceBus = this.ctx.createGain();
    this.sourceBus.gain.value = 1.0;

    this.masterGain = this.ctx.createGain();
    this.masterGain.gain.value = this.volume;

    this.analyserMain = this.ctx.createAnalyser();
    this.analyserMain.fftSize = 1024;
    this.analyserMain.smoothingTimeConstant = 0.8;

    const splitter = this.ctx.createChannelSplitter(2);
    this.analyserL = this.ctx.createAnalyser();
    this.analyserR = this.ctx.createAnalyser();
    this.analyserL.fftSize = 256;
    this.analyserR.fftSize = 256;

    this.sourceBus.connect(this.analyserMain);
    this.sourceBus.connect(splitter);
    splitter.connect(this.analyserL, 0);
    splitter.connect(this.analyserR, 1);
    this.sourceBus.connect(this.masterGain);
    this.masterGain.connect(this.ctx.destination);

    this.audioEl = new Audio();
    this.audioEl.addEventListener('loadedmetadata', () => {
      if (this.track && Number.isFinite(this.audioEl.duration)) {
        this.duration = this.audioEl.duration;
        this.track.duration = this.duration;
      }
    });
    this.mediaSource = this.ctx.createMediaElementSource(this.audioEl);
    this.mediaSource.connect(this.sourceBus);

    this.fftData = new Uint8Array(this.analyserMain.frequencyBinCount);
    this.waveData = new Uint8Array(this.analyserMain.frequencyBinCount);
  }

  loadTrack(track, autoPlay = false) {
    this.pause();
    this.track = track;
    this.duration = track?.duration || 0;
    this.currentTime = 0;
    if (track?.localUrl) {
      this.ensureContext();
      this.audioEl.src = track.localUrl;
      this.audioEl.load();
    }
    if (autoPlay) this.play();
  }

  play() {
    if (!this.track?.localUrl) return;
    this.ensureContext();
    this.isPlaying = true;
    this.audioEl.play().catch(() => { this.isPlaying = false; });
  }

  pause() {
    this.isPlaying = false;
    this.audioEl?.pause();
  }

  togglePlay() {
    if (this.isPlaying) this.pause();
    else this.play();
    return this.isPlaying;
  }

  seek(seconds) {
    const clamped = Math.max(0, Math.min(this.duration, seconds));
    this.currentTime = clamped;
    if (this.audioEl && this.track?.localUrl) this.audioEl.currentTime = clamped;
  }

  setVolume(norm) {
    this.volume = Math.max(0, Math.min(1, norm));
    if (this.masterGain && this.ctx) {
      this.masterGain.gain.setTargetAtTime(this.volume, this.ctx.currentTime, 0.02);
    }
  }

  tickTime(onTrackEnd) {
    if (this.isPlaying && this.audioEl) {
      this.currentTime = this.audioEl.currentTime || 0;
      if (this.audioEl.ended) onTrackEnd();
    }
    return this.currentTime;
  }

  getStereoLevels() {
    if (!this.analyserL || !this.isPlaying) return { left: 0, right: 0 };
    this.analyserL.getFloatTimeDomainData(this.leftBuf);
    this.analyserR.getFloatTimeDomainData(this.rightBuf);

    let sumL = 0;
    let sumR = 0;
    for (let i = 0; i < this.leftBuf.length; i++) {
      sumL += this.leftBuf[i] * this.leftBuf[i];
      sumR += this.rightBuf[i] * this.rightBuf[i];
    }
    const rmsL = Math.sqrt(sumL / this.leftBuf.length);
    const rmsR = Math.sqrt(sumR / this.rightBuf.length);
    const dbL = rmsL > 0.0001 ? Math.max(-60, 20 * Math.log10(rmsL * 2.6)) : -60;
    const dbR = rmsR > 0.0001 ? Math.max(-60, 20 * Math.log10(rmsR * 2.6)) : -60;

    return {
      left: Math.min(1, Math.max(0, (dbL + 48) / 48)),
      right: Math.min(1, Math.max(0, (dbR + 48) / 48)),
    };
  }

  getSpectrumAndWave() {
    if (!this.analyserMain || !this.isPlaying) {
      this.fftData.fill(0);
      this.waveData.fill(128);
      return { fft: this.fftData, wave: this.waveData };
    }
    this.analyserMain.getByteFrequencyData(this.fftData);
    this.analyserMain.getByteTimeDomainData(this.waveData);
    return { fft: this.fftData, wave: this.waveData };
  }

  /* ---- Nintendo-Style Tactile UI Sound FX Synthesizer (DSi / 3DS / Switch feel) ---- */
  playSfx(type = 'tick') {
    this.ensureContext();
    if (!this.ctx) return;
    const ctx = this.ctx;
    const now = ctx.currentTime;

    const tone = (freqStart, freqEnd, dur, vol, wave = 'sine', delay = 0) => {
      const t0 = now + delay;
      const osc = ctx.createOscillator();
      const gain = ctx.createGain();
      osc.type = wave;
      osc.frequency.setValueAtTime(freqStart, t0);
      if (freqEnd !== freqStart) {
        osc.frequency.exponentialRampToValueAtTime(Math.max(40, freqEnd), t0 + dur);
      }
      gain.gain.setValueAtTime(0.0001, t0);
      gain.gain.linearRampToValueAtTime(vol, t0 + 0.006);
      gain.gain.exponentialRampToValueAtTime(0.0001, t0 + dur);
      osc.connect(gain);
      gain.connect(ctx.destination);
      osc.start(t0);
      osc.stop(t0 + dur + 0.01);
    };

    if (type === 'press') {
      // Crisp mechanical dome switch press-down ("tock")
      tone(520, 310, 0.024, 0.075, 'triangle', 0);
      tone(1240, 880, 0.012, 0.032, 'sine', 0);
    } else if (type === 'release') {
      // Lighter spring-back release ("tick-up")
      tone(760, 1080, 0.022, 0.055, 'triangle', 0);
      tone(1680, 2100, 0.012, 0.025, 'sine', 0.004);
    } else if (type === 'tick') {
      // Soft glassy wooden pop (D-Pad / tap)
      tone(920, 1280, 0.028, 0.08, 'triangle', 0);
    } else if (type === 'deck:down') {
      tone(420, 260, 0.022, 0.11, 'triangle', 0);
    } else if (type === 'deck:up') {
      tone(1560, 1840, 0.026, 0.065, 'sine', 0);
    } else if (type === 'deck') {
      // Crisp Switch Joy-Con click snap (L1 / R1 / Deck switch)
      tone(420, 260, 0.022, 0.11, 'triangle', 0);
      tone(1560, 1840, 0.026, 0.06, 'sine', 0.008);
    } else if (type === 'confirm:down') {
      tone(1046.5, 1046.5, 0.065, 0.09, 'sine', 0);
    } else if (type === 'confirm:up') {
      tone(1568.0, 1568.0, 0.095, 0.085, 'triangle', 0);
    } else if (type === 'confirm') {
      // Classic Nintendo warm two-note chime (C6 -> G6)
      tone(1046.5, 1046.5, 0.065, 0.09, 'sine', 0);
      tone(1568.0, 1568.0, 0.095, 0.085, 'triangle', 0.045);
    } else if (type === 'back:down') {
      tone(784.0, 740.0, 0.045, 0.08, 'triangle', 0);
    } else if (type === 'back:up') {
      tone(587.3, 520.0, 0.065, 0.07, 'sine', 0);
    } else if (type === 'back') {
      // Gentle downward wooden pluck (G5 -> D5)
      tone(784.0, 740.0, 0.045, 0.08, 'triangle', 0);
      tone(587.3, 520.0, 0.065, 0.07, 'sine', 0.036);
    } else if (type === 'play:down') {
      tone(784.0, 784.0, 0.055, 0.075, 'sine', 0);
    } else if (type === 'play:up') {
      tone(1174.7, 1174.7, 0.085, 0.08, 'triangle', 0);
    } else if (type === 'play') {
      // Bright rising 2-tone fifth (G5 -> D6, mirror of Pause)
      tone(784.0, 784.0, 0.055, 0.075, 'sine', 0);
      tone(1174.7, 1174.7, 0.085, 0.08, 'triangle', 0.048);
    } else if (type === 'pause:down') {
      tone(1174.7, 1140.0, 0.055, 0.07, 'sine', 0);
    } else if (type === 'pause:up') {
      tone(784.0, 760.0, 0.08, 0.07, 'triangle', 0);
    } else if (type === 'pause') {
      // Soft damped descending pair (D6 -> G5)
      tone(1174.7, 1140.0, 0.055, 0.07, 'sine', 0);
      tone(784.0, 760.0, 0.08, 0.07, 'triangle', 0.048);
    } else if (type === 'star') {
      // Sparkly Nintendo star collect chime (C6 -> E6 -> G6 -> C7)
      tone(1046.5, 1046.5, 0.055, 0.08, 'sine', 0);
      tone(1318.5, 1318.5, 0.055, 0.08, 'sine', 0.038);
      tone(1568.0, 1568.0, 0.06, 0.08, 'sine', 0.076);
      tone(2093.0, 2093.0, 0.13, 0.085, 'triangle', 0.114);
    } else if (type === 'unstar') {
      tone(659.3, 523.3, 0.065, 0.07, 'triangle', 0);
    } else if (type === 'stage:down') {
      tone(1174.7, 1568.0, 0.065, 0.075, 'sine', 0);
    } else if (type === 'stage:up') {
      tone(1760.0, 1760.0, 0.075, 0.06, 'triangle', 0);
    } else if (type === 'stage') {
      // Crisp glass shimmer for Top Stage switch
      tone(1174.7, 1760.0, 0.075, 0.075, 'sine', 0);
      tone(1760.0, 1760.0, 0.07, 0.05, 'triangle', 0.04);
    } else if (type === 'add:down') {
      tone(1396.9, 1396.9, 0.05, 0.08, 'sine', 0);
    } else if (type === 'add:up') {
      tone(1760.0, 1760.0, 0.08, 0.08, 'sine', 0);
    } else if (type === 'add') {
      // Cheerful bubble confirm (F6 -> A6)
      tone(1396.9, 1396.9, 0.05, 0.08, 'sine', 0);
      tone(1760.0, 1760.0, 0.08, 0.08, 'sine', 0.04);
    } else if (type === 'dim') {
      // Subtle soft power-dim tone
      tone(660, 440, 0.08, 0.07, 'sine', 0);
    } else if (type === 'bump') {
      // Soft Nintendo DS boundary thud when hitting L1/R1 edge
      tone(210, 140, 0.055, 0.09, 'triangle', 0);
    }
  }
}

window.DECK_AUDIO = { DeckAudioEngine };
