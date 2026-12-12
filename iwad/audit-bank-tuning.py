"""Check acoustic roots of packed FS32 ROM banks without rewriting their PCM."""

import argparse
import base64
import json
from pathlib import Path

import numpy as np


def fundamental(samples, rate):
    # Measure recurring waveform periods. The largest FFT bin is often a
    # guitar's second harmonic or one of the organ's upper stops.
    width = round(rate * .16)
    min_lag, max_lag = max(2, round(rate / 1900)), round(rate / 23)
    estimates = []
    for start in range(0, min(len(samples) - width + 1, rate // 2), width // 2):
        signal = samples[start:start + width]
        signal = signal - signal.mean()
        if np.std(signal) < .002:
            continue
        autocorrelation = np.fft.irfft(np.abs(np.fft.rfft(signal, 2 * width))**2)[:max_lag + 1]
        energy = np.r_[0, np.cumsum(signal**2)]
        lags = np.arange(max_lag + 1)
        difference = np.maximum(energy[width - lags] + energy[width] - energy[lags] - 2 * autocorrelation, 0)
        difference[1:] *= lags[1:] / np.maximum(np.cumsum(difference[1:]), 1e-12)
        valleys = np.flatnonzero((difference[1:-1] < difference[:-2]) &
                                 (difference[1:-1] <= difference[2:])) + 1
        candidates = valleys[(valleys >= min_lag) & (difference[valleys] < .19)]
        if len(candidates):
            lag = candidates[0]
            left, center, right = difference[lag - 1:lag + 2]
            correction = (left - right) / (2 * max(1e-12, left + right - 2 * center))
            estimates.append(rate / (lag + correction))
    if not estimates:
        return None
    center = float(np.median(estimates))
    inliers = [hz for hz in estimates if abs(np.log2(hz / center)) < .05]
    return float(np.median(inliers)) if len(inliers) * 2 > len(estimates) else None


def rows(path):
    lines = [s for s in path.read_text(encoding='utf-8').splitlines() if not s.startswith('//')]
    payload = '\n'.join(lines).split('=', 1)[1].strip().removesuffix(';')
    bank = json.loads(payload)
    if isinstance(bank, dict):
        for role, takes in bank.items():
            if role not in {'bronze', 'block', 'clinker', 'heel', 'husk'}:
                for root_hz, packed in takes:
                    yield role, root_hz, packed, 16000
        return
    for program, root, packed, *_ in bank:
        if program < 128 and program not in {47, 117, 118}:
            yield f'program {program}, MIDI {root}', 440 * 2**((root - 69) / 12), packed, 22050


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('banks', nargs='+', type=Path)
    args = parser.parse_args()
    mismatches = 0
    for path in args.banks:
        measured = unconfirmed = 0
        for label, expected, encoded, rate in rows(path):
            log = np.frombuffer(base64.b64decode(encoded), dtype=np.int8).astype(float) / 127
            hz = fundamental(np.sign(log) * np.expm1(np.abs(log) * np.log(256)) / 255, rate)
            if hz is None:
                print(f'{path.name}: {label}: no stable fundamental; listen before approving the root')
                unconfirmed += 1
                continue
            measured += 1
            cents = 1200 * np.log2(hz / expected)
            if abs(cents) > 85:
                print(f'{path.name}: {label}: {hz:.1f} Hz measured, {expected:.1f} Hz declared ({cents:+.0f} cents)')
                mismatches += 1
        print(f'{path.name}: {measured} measured, {unconfirmed} need listening')
    return int(mismatches > 0)


if __name__ == '__main__':
    raise SystemExit(main())
