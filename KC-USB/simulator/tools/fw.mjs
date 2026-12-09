/*
 * fw.mjs: which board the simulator's tests and tools run, and where its firmware is built.
 * The board: board.json (the matrix lines' pins, every LED, the buttons, the outline, the capacitance on
 * VCC); the firmware: ../firmware/build/ (make there).
 */
import { readFileSync } from 'fs';
import { dirname, join } from 'path';
import { fileURLToPath } from 'url';

const root = join(dirname(fileURLToPath(import.meta.url)), '..');

export const BOARD_FILE = join(root, 'board.json');
export const BOARD = JSON.parse(readFileSync(BOARD_FILE, 'utf8'));
export const FW_BUILD = join(root, '..', 'firmware', 'build');
export const fw = (...parts) => join(FW_BUILD, ...parts);
