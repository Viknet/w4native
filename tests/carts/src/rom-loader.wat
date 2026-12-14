;; SPDX-License-Identifier: ISC
;; rom-loader.wasm: a regression cart for carts that need more than 64 KiB and
;; take a file at run time (like the wasm4-metaboy Game Boy emulator). Its
;; memory is 2 pages; its ROM buffer is at 0x10000 (the second page). loadRom
;; records the size and a checksum; every frame writes them, the memory size,
;; the ROM's last byte and a counter kept in the second page into the
;; framebuffer, so the golden hashes check the larger memory, the handoff and
;; that savestates keep the second page. Gamepad 2's buttons go there too
;; (tests/menu: a pad's Start/Select reach a cart that loads a file as them).
;;
;;   wat2wasm rom-loader.wat -o ../rom-loader.wasm
;; The golden test hands it tests/input/rom-loader.rom (tests/run.sh: --rom).
(module
  (import "env" "memory" (memory 1 2))

  (global $size (mut i32) (i32.const 0))
  (global $sum (mut i32) (i32.const 0))

  (func (export "getRomBuffer") (param i32) (result i32)
    (i32.const 0x10000))

  (func (export "loadRom") (param $n i32)
    (local $i i32)
    (global.set $size (local.get $n))
    (global.set $sum (i32.const 0))
    (block $done
      (loop $next
        (br_if $done (i32.ge_u (local.get $i) (local.get $n)))
        (global.set $sum
          (i32.add (i32.mul (global.get $sum) (i32.const 31))
                   (i32.load8_u offset=0x10000 (local.get $i))))
        (local.set $i (i32.add (local.get $i) (i32.const 1)))
        (br $next))))

  (func (export "update")
    ;; a counter at the end of the second page
    (i32.store (i32.const 0x1fff0) (i32.add (i32.load (i32.const 0x1fff0)) (i32.const 1)))
    (i32.store (i32.const 0xa0) (memory.size))
    (i32.store (i32.const 0xa4) (global.get $size))
    (i32.store (i32.const 0xa8) (global.get $sum))
    (i32.store (i32.const 0xac)
      (if (result i32) (global.get $size)
        (then (i32.load8_u offset=0xffff (global.get $size)))   ;; the last byte: 0x10000 + size - 1
        (else (i32.const -1))))
    (i32.store (i32.const 0xb0) (i32.load (i32.const 0x1fff0)))
    (i32.store8 (i32.const 0xb4) (i32.load8_u (i32.const 0x17))))   ;; gamepad 2
)
