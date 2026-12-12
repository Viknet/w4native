;; SPDX-License-Identifier: ISC
;; wasm2-features.wasm: a regression cart for the WebAssembly 2.0 features
;; added to the vendored wasm3 (reference types, tables, bulk memory and
;; table operations, passive segments, multi-value). update() runs them all
;; with values that change every frame and writes every result into the
;; framebuffer, so the golden video hash checks them. Its hashes were checked
;; against V8 when the cart was made.
;;
;;   wat2wasm wasm2-features.wat -o ../wasm2-features.wasm
(module
  (import "env" "memory" (memory 1))

  (type $i2i (func (param i32) (result i32)))

  (table $t0 4 funcref)
  (table $t1 1 8 funcref)
  (table $ext 2 externref)

  (elem $passive funcref (ref.func $double) (ref.func $square) (ref.null func))
  (elem declare func $inc)

  (data $bytes "\11\22\33\44\55\66\77\88")

  (global $frame (mut i32) (i32.const 0))
  (global $out (mut i32) (i32.const 0))

  (func $double (type $i2i) (i32.mul (local.get 0) (i32.const 2)))
  (func $square (type $i2i) (i32.mul (local.get 0) (local.get 0)))
  (func $inc (type $i2i) (i32.add (local.get 0) (i32.const 1)))

  ;; multi-value results
  (func $divmod (param i32 i32) (result i32 i32)
    (i32.div_u (local.get 0) (local.get 1))
    (i32.rem_u (local.get 0) (local.get 1)))

  ;; append one i32 to the framebuffer
  (func $put (param i32)
    (i32.store (i32.add (i32.const 0xa0) (global.get $out)) (local.get 0))
    (global.set $out (i32.add (global.get $out) (i32.const 4))))

  (func (export "update")
    (local $n i32) (local $f funcref) (local $e externref) (local $q i32) (local $r i32)
    (global.set $out (i32.const 0))
    (global.set $frame (i32.add (global.get $frame) (i32.const 1)))
    (local.set $n (global.get $frame))

    ;; tables: grow $t1 up to 8 with $inc, size, fill, copy into $t0
    (if (i32.lt_u (table.size $t1) (i32.const 8))
      (then (call $put (table.grow $t1 (ref.func $inc) (i32.const 1)))))
    (call $put (table.size $t1))
    (call $put (table.grow $t1 (ref.null func) (i32.const 100)))      ;; beyond the maximum: -1
    (table.fill $t1 (i32.const 0) (ref.func $square) (i32.shr_u (table.size $t1) (i32.const 1)))
    (table.copy $t0 $t1 (i32.const 2) (i32.const 0) (i32.const 2))

    ;; a passive element segment: table.init on frame 1, dropped on frame 3
    (if (i32.eq (local.get $n) (i32.const 1))
      (then (table.init $t0 $passive (i32.const 0) (i32.const 0) (i32.const 2))))
    (if (i32.eq (local.get $n) (i32.const 3))
      (then (elem.drop $passive)))
    (table.init $t0 $passive (i32.const 0) (i32.const 0) (i32.const 0))   ;; length 0: fine even when dropped

    ;; call_indirect through $t0 (from the segment and from $t1)
    (call $put (call_indirect $t0 (type $i2i) (local.get $n) (i32.and (local.get $n) (i32.const 1))))
    (call $put (call_indirect $t0 (type $i2i) (local.get $n) (i32.add (i32.const 2) (i32.and (local.get $n) (i32.const 1)))))
    (call $put (call_indirect $t1 (type $i2i) (local.get $n) (i32.sub (table.size $t1) (i32.const 1))))

    ;; references: typed select on funcref, table.get/set, ref.is_null, externref
    (local.set $f (select (result funcref) (ref.func $double) (ref.func $square) (i32.and (local.get $n) (i32.const 2))))
    (table.set $t0 (i32.const 3) (local.get $f))
    (call $put (call_indirect $t0 (type $i2i) (i32.const 7) (i32.const 3)))
    (call $put (ref.is_null (table.get $t0 (i32.const 3))))
    (table.set $t0 (i32.const 3) (ref.null func))
    (call $put (ref.is_null (table.get $t0 (i32.const 3))))
    (table.set $ext (i32.const 1) (local.get $e))
    (call $put (ref.is_null (table.get $ext (i32.const 1))))
    (call $put (table.size $ext))

    ;; multi-value: function results, a block with parameters, br_table with values
    (call $divmod (i32.mul (local.get $n) (i32.const 7)) (i32.const 5))
    (local.set $r)
    (local.set $q)
    (call $put (local.get $q))
    (call $put (local.get $r))
    (local.get $n) (i32.const 1)
    (block (param i32 i32) (result i32) (i32.sub) (i32.const 3) (i32.mul))
    (call $put)
    (call $put
      (i32.add
        (block $b0 (result i32)
          (block $b1 (result i32)
            (i32.const 10)
            (br_table $b1 $b0 $b0 (i32.rem_u (local.get $n) (i32.const 3))))
          (i32.const 100)
          (i32.add))
        (i32.const 1)))

    ;; bulk memory: a passive data segment until frame 10, then dropped
    (if (i32.lt_u (local.get $n) (i32.const 10))
      (then (memory.init $bytes (i32.const 0x1a0) (i32.rem_u (local.get $n) (i32.const 4)) (i32.const 4))))
    (if (i32.eq (local.get $n) (i32.const 10))
      (then (data.drop $bytes)))
    (memory.copy (i32.const 0x1c0) (i32.const 0x1a0) (i32.const 8))
    (memory.fill (i32.const 0x1e0) (i32.and (local.get $n) (i32.const 0xff)) (i32.const 16))

    ;; saturating conversions and sign extension (2.0, already in wasm3)
    (call $put (i32.trunc_sat_f32_s (f32.mul (f32.convert_i32_s (local.get $n)) (f32.const 1e9))))
    (call $put (i32.extend8_s (i32.mul (local.get $n) (i32.const 37))))
  )
)
