;; Custom appended helper functions (appended after original defined functions so all existing indices stay unchanged)
  (func $f_world_shop_price (type $t160) (param $desc i32) (param $discount i32) (result i64)
    (local $type i32) (local $rarity i32) (local $raw i32) (local $pct i32) (local $table_ptr i32) (local $base i64) (local $fval f64)
    call $f0429_initPetalTable
    local.get $desc
    i32.const 255
    i32.and
    local.set $type
    local.get $desc
    i32.const 8
    i32.shr_u
    i32.const 255
    i32.and
    local.set $rarity
    block $have_base
      global.get $g_shop_table_ptr
      local.tee $table_ptr
      i32.const 0
      i32.ne
      local.get $type
      i32.const 118
      i32.le_u
      i32.and
      local.get $rarity
      i32.const 9
      i32.le_u
      i32.and
      if $has_table
        local.get $table_ptr
        local.get $type
        i32.const 10
        i32.mul
        local.get $rarity
        i32.add
        i32.const 2
        i32.shl
        i32.add
        i32.load
        local.tee $raw
        i32.const -1
        i32.eq
        if $is_disabled
          i64.const 0
          return
        end
        local.get $raw
        i32.const 0
        i32.ne
        if $has_override
          local.get $raw
          i64.extend_i32_u
          local.set $base
          br $have_base
        end
      end
      block $calc_base (result i64)
        local.get $rarity
        i32.const 3
        i32.shl
        i32.const 444272
        i32.add
        f64.load
        local.get $type
        i32.const 40
        i32.mul
        i32.const 5716272
        i32.add
        f32.load
        f64.promote_f32
        f64.mul
        local.tee $fval
        f64.abs
        f64.const 0x1p+63
        f64.lt
        if $in_range
          local.get $fval
          i64.trunc_f64_s
          br $calc_base
        end
        i64.const -9223372036854775808
      end
      local.tee $base
      i64.const 0
      local.get $base
      i64.const 0
      i64.gt_s
      select
      local.set $base
    end
    local.get $base
    i64.eqz
    if $zero_base
      i64.const 0
      return
    end
    i32.const 0
    local.set $pct
    local.get $discount
    i32.const 1
    i32.eq
    if $disc1
      i32.const 10
      local.set $pct
    else
      local.get $discount
      i32.const 2
      i32.eq
      if $disc2
        i32.const 20
        local.set $pct
      else
        local.get $discount
        i32.const 3
        i32.eq
        if $disc3
          i32.const 50
          local.set $pct
        else
          local.get $discount
          i32.const 101
          i32.sub
          i32.const 98
          i32.le_u
          if $disc_custom
            local.get $discount
            i32.const 100
            i32.sub
            local.set $pct
          end
        end
      end
    end
    local.get $pct
    i32.const 0
    i32.gt_u
    if $apply_disc
      local.get $base
      i32.const 100
      local.get $pct
      i32.sub
      i64.extend_i32_u
      i64.mul
      i64.const 100
      i64.div_u
      local.tee $base
      i64.eqz
      if $min_one
        i64.const 1
        local.set $base
      end
    end
    local.get $base)
  (func $f_world_shop_discount_pct (type $t75) (param $discount i32) (result f64)
    local.get $discount
    i32.const 1
    i32.eq
    if $d1
      f64.const 10.0
      return
    end
    local.get $discount
    i32.const 2
    i32.eq
    if $d2
      f64.const 20.0
      return
    end
    local.get $discount
    i32.const 3
    i32.eq
    if $d3
      f64.const 50.0
      return
    end
    local.get $discount
    i32.const 101
    i32.sub
    i32.const 98
    i32.le_u
    if $d_custom
      local.get $discount
      i32.const 100
      i32.sub
      f64.convert_i32_u
      return
    end
    f64.const 0.0)
  (func $f_world_guild_slot_base (type $t5) (param $base i32) (param $idx i32) (param $stride i32) (result i32)
    local.get $idx
    i32.const 100
    i32.ge_u
    if $hi (result i32)
      local.get $idx
      i32.const 199
      local.get $idx
      i32.const 200
      i32.lt_u
      select
      i32.const 100
      i32.sub
      local.get $stride
      i32.mul
      local.get $base
      i32.const 6840
      i32.add
      i32.add
    else
      local.get $base
      local.get $idx
      local.get $stride
      i32.mul
      i32.add
    end)
  (func $f_world_guild_init_bank1 (type $t1) (param $bank1 i32)
    (local $ptr i32) (local $end i32)
    local.get $bank1
    i32.const 0
    i32.const 6840
    call $f0396_memset
    drop
    local.get $bank1
    i32.const 3568
    i32.add
    local.set $ptr
    local.get $bank1
    i32.const 4768
    i32.add
    local.set $end
    loop $init_nodes
      local.get $ptr
      local.get $ptr
      i32.store offset=4
      local.get $ptr
      local.get $ptr
      i32.store offset=8
      local.get $ptr
      i32.const 12
      i32.add
      local.tee $ptr
      local.get $end
      i32.ne
      br_if $init_nodes
    end)
  (func $f_world_guild_free_bank1 (type $t1) (param $bank1 i32)
    (local $ptr i32) (local $end i32) (local $next i32) (local $prev i32)
    local.get $bank1
    i32.const 5180
    i32.add
    local.set $ptr
    local.get $bank1
    i32.const 6380
    i32.add
    local.set $end
    loop $free_accounts
      local.get $ptr
      i32.load8_s offset=11
      i32.const 0
      i32.lt_s
      if $free_acc_long
        local.get $ptr
        i32.load
        call $f0362_free
      end
      local.get $ptr
      i32.const 12
      i32.add
      local.tee $ptr
      local.get $end
      i32.ne
      br_if $free_accounts
    end
    local.get $bank1
    i32.const 3568
    i32.add
    local.set $ptr
    local.get $bank1
    i32.const 4768
    i32.add
    local.set $end
    loop $unlink_nodes
      local.get $ptr
      i32.load offset=4
      local.tee $next
      local.get $ptr
      i32.load offset=8
      local.tee $prev
      i32.store offset=8
      local.get $prev
      local.get $next
      i32.store offset=4
      local.get $ptr
      i32.const 12
      i32.add
      local.tee $ptr
      local.get $end
      i32.ne
      br_if $unlink_nodes
    end
    local.get $bank1
    i32.const 32
    i32.add
    local.set $ptr
    local.get $bank1
    i32.const 1232
    i32.add
    local.set $end
    loop $free_names
      local.get $ptr
      i32.load8_s offset=11
      i32.const 0
      i32.lt_s
      if $free_name_long
        local.get $ptr
        i32.load
        call $f0362_free
      end
      local.get $ptr
      i32.const 12
      i32.add
      local.tee $ptr
      local.get $end
      i32.ne
      br_if $free_names
    end)
  (func $f_world_guild_rows_ptr (type $t8) (result i32)
    (local $ptr i32)
    global.get $g_guild_rows_200
    local.tee $ptr
    if $ready
      local.get $ptr
      return
    end
    i32.const 465648
    call $f0369_malloc
    local.tee $ptr
    i32.const 0
    i32.const 465648
    call $f0396_memset
    drop
    local.get $ptr
    global.set $g_guild_rows_200
    local.get $ptr)
  (func $f_world_guild_hud_labels_ptr (type $t8) (result i32)
    (local $ptr i32)
    global.get $g_guild_hud_labels_200
    local.tee $ptr
    if $ready
      local.get $ptr
      return
    end
    i32.const 9600
    call $f0369_malloc
    local.tee $ptr
    i32.const 0
    i32.const 9600
    call $f0396_memset
    drop
    local.get $ptr
    global.set $g_guild_hud_labels_200
    local.get $ptr)
  ;; Shared memory bridge & native UI controls for extended Game Settings checkboxes
  ;; and Talents preset 1..5 buttons (zero JS Canvas 2D overlay hooks).
  ;; Bridge layout (total 16384 bytes):
  ;;   0..3:   u32 magic = 0x57554931 ('WUI1')
  ;;   4..7:   u32 version = 1
  ;;   8:      u8  autoSwitchTalents
  ;;   9:      u8  hideLowRarityDrops
  ;;   10:     u8  activePresetSlot (0..4, 255 = none)
  ;;   11:     u8  presetSavedMask (bit 0..4)
  ;;   12..15: u32 settingsDirtySeq (incremented by WASM on native click)
  ;;   16..19: u32 presetActionSeq (incremented by WASM on native click/right-click)
  ;;   20:     u8  presetActionKind (1=left, 2=right, 3=shift+left, 4=alt+right)
  ;;   21:     u8  presetActionSlot (0..4)
  ;;   22:     u8  talentsVisibleFlag (set to 1 by WASM each frame Talents draws)
  ;;   23:     u8  settingsVisibleFlag (set to 1 by WASM each frame GameSettings draws)
  ;;   24..27: u32 stringsGen (incremented by JS when UTF-8 label/tooltip buffers update)
  ;;   28..31: u32 syncedStringsGen (internal WASM cache)
  ;;   32..35: f32 autoSwitchAnim
  ;;   36..39: f32 hideDropsAnim
  ;;   40..47: f64 animLastClock
  ;;   48..51: u32 animInit
  ;;   52..55: u32 hoveredPresetSlot (0..4 or -1)
  ;;   64..103:  f32[10] settingsRowBounds (2 x 5 floats: left, top, right, bottom, activeFlag)
  ;;   112..211: f32[25] talentBtnBounds (5 x 5 floats: left, top, right, bottom, activeFlag)
  ;;   256..1023:   char[256] label0 (autoSwitch), label1 (hideDrops), reserved
  ;;   1024..2303:  char[256] presetTitle[0..4] (5 x 256)
  ;;   2304..3583:  char[256] presetSub[0..4]   (5 x 256)
  ;;   4096..8575:  7 x 640-byte native UiControl instances:
  ;;                [0]=cb0 (+4096), [1]=cb1 (+4736), [2..6]=preset0..4 (+5376,+6016,+6656,+7296,+7936)
  ;;   8704..9983:  19 x 64-byte native StyledText instances:
  ;;                [0..1]=settings labels (+8704,+8768)
  ;;                [2..6]=preset digits "1".."5" (+8832..+9088)
  ;;                [7..11]=preset tooltip titles (+9152..+9408)
  ;;                [12..16]=preset tooltip subs (+9472..+9728)
  (func $f_world_ui_init_control (type $t1) (param $ctrl i32)
    local.get $ctrl
    call $f0730_initGestureControl
    drop
    local.get $ctrl
    i32.const 4428252
    i32.store)
  (func $f_world_ui_set_styled_text (type $t12) (param $st i32) (param $utf8 i32) (param $color_rgb i32) (param $font_size f32)
    (local $len i32) (local $p i32) (local $frame i32)
    ;; Compute C-string length (max 250 bytes)
    i32.const 0
    local.set $len
    block $len_done
      loop $len_loop
        local.get $len
        i32.const 250
        i32.ge_u
        br_if $len_done
        local.get $utf8
        local.get $len
        i32.add
        i32.load8_u
        i32.eqz
        br_if $len_done
        local.get $len
        i32.const 1
        i32.add
        local.set $len
        br $len_loop
      end
    end
    ;; Free previous heap string if SSO high bit (offset 31 sign bit) is set
    local.get $st
    i32.load8_s offset=31
    i32.const 0
    i32.lt_s
    if $free_old
      local.get $st
      i32.load offset=20
      local.tee $p
      if $nonnull
        local.get $p
        call $f0362_free
      end
    end
    ;; Zero the 64-byte StyledText slot before init
    local.get $st
    i32.const 0
    i32.const 64
    call $f0396_memset
    drop
    ;; Prepare fill & stroke RGB on stack
    global.get $g0
    i32.const 16
    i32.sub
    local.tee $frame
    global.set $g0
    local.get $frame
    local.get $color_rgb
    i32.const 255
    i32.and
    i32.store8 offset=0
    local.get $frame
    local.get $color_rgb
    i32.const 8
    i32.shr_u
    i32.const 255
    i32.and
    i32.store8 offset=1
    local.get $frame
    local.get $color_rgb
    i32.const 16
    i32.shr_u
    i32.const 255
    i32.and
    i32.store8 offset=2
    local.get $frame
    i32.const 0
    i32.store offset=4
    local.get $st
    local.get $utf8
    local.get $len
    local.get $font_size
    local.get $frame
    f32.const 0x1.eb851ep-4 (;=0.12;)
    local.get $frame
    i32.const 4
    i32.add
    call $f0402_initStyledText
    drop
    local.get $frame
    i32.const 16
    i32.add
    global.set $g0)
  (func $f_world_ui_bridge_ptr (type $t8) (result i32)
    (local $ptr i32) (local $i i32) (local $frame i32)
    global.get $g_world_ui_bridge_ptr
    local.tee $ptr
    if $ready
      local.get $ptr
      return
    end
    i32.const 16384
    call $f0369_malloc
    local.tee $ptr
    i32.const 0
    i32.const 16384
    call $f0396_memset
    drop
    ;; Magic & version
    local.get $ptr
    i32.const 1465207089
    i32.store offset=0
    local.get $ptr
    i32.const 1
    i32.store offset=4
    local.get $ptr
    i32.const 255
    i32.store8 offset=10
    local.get $ptr
    i32.const -1
    i32.store offset=52
    ;; Initialize 7 native UiControl instances (2 settings checkboxes + 5 talent preset buttons)
    i32.const 0
    local.set $i
    loop $init_ctrls
      local.get $ptr
      i32.const 4096
      i32.add
      local.get $i
      i32.const 640
      i32.mul
      i32.add
      call $f_world_ui_init_control
      local.get $i
      i32.const 1
      i32.add
      local.tee $i
      i32.const 7
      i32.lt_u
      br_if $init_ctrls
    end
    ;; Initialize native Super Craft chat pill control (+10496), enabled=1 (+10240),
    ;; and default label "Super Craft" (+10368 / StyledText +10432, Super green #2bffa3)
    local.get $ptr
    i32.const 10496
    i32.add
    call $f_world_ui_init_control
    local.get $ptr
    i32.const 1
    i32.store8 offset=10240
    local.get $ptr
    i32.const 1701868883
    i32.store offset=10368
    local.get $ptr
    i32.const 1917001842
    i32.store offset=10372
    local.get $ptr
    i32.const 7628385
    i32.store offset=10376
    local.get $ptr
    i32.const 10432
    i32.add
    local.get $ptr
    i32.const 10368
    i32.add
    i32.const 10747691
    f32.const 14.0
    call $f_world_ui_set_styled_text
    ;; Initialize default digit StyledTexts "1".."5" at bridge + 8832 + i*64
    global.get $g0
    i32.const 16
    i32.sub
    local.tee $frame
    global.set $g0
    i32.const 0
    local.set $i
    loop $init_digits
      local.get $frame
      i32.const 49
      local.get $i
      i32.add
      i32.store8 offset=0
      local.get $frame
      i32.const 0
      i32.store8 offset=1
      local.get $ptr
      i32.const 8832
      i32.add
      local.get $i
      i32.const 64
      i32.mul
      i32.add
      local.get $frame
      i32.const 16777215
      f32.const 14.0
      call $f_world_ui_set_styled_text
      local.get $i
      i32.const 1
      i32.add
      local.tee $i
      i32.const 5
      i32.lt_u
      br_if $init_digits
    end
    local.get $frame
    i32.const 16
    i32.add
    global.set $g0
    local.get $ptr
    global.set $g_world_ui_bridge_ptr
    local.get $ptr)
  (func $f_world_ui_sync_strings (type $t1) (param $bridge i32)
    (local $gen i32) (local $i i32)
    local.get $bridge
    i32.load offset=24
    local.tee $gen
    local.get $bridge
    i32.load offset=28
    i32.eq
    if $up_to_date
      return
    end
    local.get $bridge
    local.get $gen
    i32.store offset=28
    ;; Rebuild settings labels [0..1] (16px white, black stroke 0.12)
    local.get $bridge
    i32.const 8704
    i32.add
    local.get $bridge
    i32.const 256
    i32.add
    i32.const 16777215
    f32.const 16.0
    call $f_world_ui_set_styled_text
    local.get $bridge
    i32.const 8768
    i32.add
    local.get $bridge
    i32.const 512
    i32.add
    i32.const 16777215
    f32.const 16.0
    call $f_world_ui_set_styled_text)
  (func $f_world_ui_translate_ctx (type $t33) (param $ctx i32) (param $dx f32) (param $dy f32)
    (local $a f32) (local $b f32) (local $c f32) (local $d f32)
    local.get $ctx
    i32.const 1
    i32.store8 offset=48
    local.get $ctx
    f32.load offset=0
    local.set $a
    local.get $ctx
    f32.load offset=4
    local.set $b
    local.get $ctx
    f32.load offset=8
    local.set $c
    local.get $ctx
    f32.load offset=12
    local.set $d
    local.get $ctx
    local.get $ctx
    f32.load offset=16
    local.get $a
    local.get $dx
    f32.mul
    local.get $c
    local.get $dy
    f32.mul
    f32.add
    f32.add
    f32.store offset=16
    local.get $ctx
    local.get $ctx
    f32.load offset=20
    local.get $b
    local.get $dx
    f32.mul
    local.get $d
    local.get $dy
    f32.mul
    f32.add
    f32.add
    f32.store offset=20)
  (func $f_world_ui_register_rect_control (type $t100) (param $ctx i32) (param $ctrl i32) (param $frame_buf i32) (param $x f32) (param $y f32) (param $w f32) (param $h f32)
    ;; Builds a transformed rect path in $frame_buf (needs 448 bytes), registers $ctrl with $f0426_registerFrameControl, and cleans up temp path.
    (local $tmp i32) (local $rc i32)
    local.get $frame_buf
    local.get $ctx
    local.get $x
    local.get $y
    local.get $w
    local.get $h
    call $f0418_buildTransformedRectPath
    local.get $ctrl
    i32.const 1
    i32.store8 offset=628
    local.get $ctrl
    local.get $frame_buf
    call $f0426_registerFrameControl
    block $c1
      local.get $frame_buf
      i32.load8_u offset=428
      i32.eqz
      br_if $c1
      local.get $frame_buf
      i32.load offset=424
      local.tee $tmp
      i32.const -1
      i32.eq
      br_if $c1
      local.get $tmp
      call $f0372_canvas_releasePath
      local.get $frame_buf
      i32.const -1
      i32.store offset=424
    end
    block $c2
      local.get $frame_buf
      i32.load8_u offset=420
      i32.eqz
      br_if $c2
      local.get $frame_buf
      i32.load offset=412
      local.tee $tmp
      i32.eqz
      br_if $c2
      local.get $tmp
      local.get $tmp
      i32.load
      local.tee $rc
      i32.const 1
      i32.sub
      i32.store
      local.get $rc
      i32.const 1
      i32.ne
      br_if $c2
      local.get $tmp
      i32.const 4
      i32.add
      call $f0371_releaseOwnedEntries
      local.get $tmp
      call $f0362_free
    end
    block $c3
      local.get $frame_buf
      i32.load8_u offset=388
      i32.const 1
      i32.and
      i32.eqz
      br_if $c3
      local.get $frame_buf
      i32.load offset=380
      local.tee $tmp
      i32.eqz
      br_if $c3
      local.get $tmp
      call $f0362_free
    end
    block $c4
      local.get $frame_buf
      i32.load8_u offset=312
      i32.const 1
      i32.and
      i32.eqz
      br_if $c4
      local.get $frame_buf
      i32.load offset=304
      local.tee $tmp
      i32.eqz
      br_if $c4
      local.get $tmp
      call $f0362_free
    end
    block $c5
      local.get $frame_buf
      i32.load8_u offset=268
      i32.const 1
      i32.and
      i32.eqz
      br_if $c5
      local.get $frame_buf
      i32.load offset=260
      local.tee $tmp
      i32.eqz
      br_if $c5
      local.get $tmp
      call $f0362_free
    end)
  ;; Draws the 2 native Game Settings checkboxes ("Auto-switch talents with loadout" &
  ;; "Hide drops below Legendary") inside $f3692_drawGameSettings right below Equip drops.
  (func $f_world_draw_extra_game_settings (type $t18) (param $ctx i32) (param $start_y f32)
    (local $bridge i32) (local $frame i32) (local $i i32) (local $ctrl i32) (local $st i32)
    (local $now f64) (local $dt f64) (local $alpha f64) (local $cur f64) (local $target f64)
    (local $anim f32) (local $inner f32) (local $half f32) (local $row_y f32) (local $text_w f32)
    (local $saved0 i64) (local $saved8 i64) (local $saved16 i64)
    (local $m_a f32) (local $m_d f32) (local $m_e f32) (local $m_f f32) (local $bptr i32)
    call $f_world_ui_bridge_ptr
    local.set $bridge
    local.get $bridge
    call $f_world_ui_sync_strings
    local.get $bridge
    i32.const 1
    i32.store8 offset=23
    ;; Compute smooth exponential animation factor matching native checkboxes (-0.0306495 * dt_ms)
    call $f0375_readClock
    local.set $now
    local.get $bridge
    i32.load offset=48
    if $has_clock
      local.get $now
      local.get $bridge
      f64.load offset=40
      f64.sub
      f64.const 0.0
      f64.max
      f64.const -0.0306495
      f64.mul
      call $f0392_expm1
      f64.neg
      f64.const 1.0
      f64.min
      local.set $alpha
    else
      local.get $bridge
      i32.const 1
      i32.store offset=48
      f64.const 1.0
      local.set $alpha
    end
    local.get $bridge
    local.get $now
    f64.store offset=40
    ;; Save current canvas affine transform (24 bytes)
    local.get $ctx
    i64.load offset=0
    local.set $saved0
    local.get $ctx
    i64.load offset=8
    local.set $saved8
    local.get $ctx
    i64.load offset=16
    local.set $saved16
    global.get $g0
    i32.const 512
    i32.sub
    local.tee $frame
    global.set $g0
    ;; Prepare RGB colors on stack: [464]=#666666, [468]=#333333, [472]=#dddddd
    local.get $frame
    i32.const 6710886 ;; 0x666666
    i32.store offset=464
    local.get $frame
    i32.const 3355443 ;; 0x333333
    i32.store offset=468
    local.get $frame
    i32.const 14540253 ;; 0xdddddd
    i32.store offset=472
    i32.const 0
    local.set $i
    loop $row_loop
      ;; Row Y = start_y + i * 45.0 (row height 35 + spacer 10)
      local.get $start_y
      local.get $i
      f32.convert_i32_u
      f32.const 45.0
      f32.mul
      f32.add
      local.set $row_y
      ;; Control = bridge + 4096 + i * 640; StyledText = bridge + 8704 + i * 64
      local.get $bridge
      i32.const 4096
      i32.add
      local.get $i
      i32.const 640
      i32.mul
      i32.add
      local.set $ctrl
      local.get $bridge
      i32.const 8704
      i32.add
      local.get $i
      i32.const 64
      i32.mul
      i32.add
      local.set $st
      ;; Check native click on this row's control (frame == 5438104 && (mouseUp440 || touch512))
      block $no_click
        local.get $ctrl
        i32.load offset=448
        i32.const 5438104
        i32.load
        i32.ne
        br_if $no_click
        local.get $ctrl
        i32.load8_u offset=440
        local.get $ctrl
        i32.load offset=512
        i32.or
        i32.eqz
        br_if $no_click
        ;; Toggle preference byte at bridge + 8 + i and bump settingsDirtySeq
        local.get $bridge
        i32.const 8
        i32.add
        local.get $i
        i32.add
        local.get $bridge
        i32.const 8
        i32.add
        local.get $i
        i32.add
        i32.load8_u
        i32.const 1
        i32.xor
        i32.store8
        local.get $bridge
        local.get $bridge
        i32.load offset=12
        i32.const 1
        i32.add
        i32.store offset=12
      end
      ;; Smoothly update checkbox fill progress (0..1)
      f64.const 1.0
      f64.const 0.0
      local.get $bridge
      i32.const 8
      i32.add
      local.get $i
      i32.add
      i32.load8_u
      select
      local.set $target
      local.get $bridge
      i32.const 32
      i32.add
      local.get $i
      i32.const 2
      i32.shl
      i32.add
      f32.load
      f64.promote_f32
      local.set $cur
      local.get $cur
      local.get $target
      local.get $cur
      f64.sub
      local.get $alpha
      f64.mul
      f64.add
      f32.demote_f64
      local.tee $anim
      local.set $anim
      local.get $bridge
      i32.const 32
      i32.add
      local.get $i
      i32.const 2
      i32.shl
      i32.add
      local.get $anim
      f32.store
      ;; Restore base transform, then translate to checkbox center (17.5, row_y + 17.5)
      local.get $ctx
      local.get $saved0
      i64.store offset=0
      local.get $ctx
      local.get $saved8
      i64.store offset=8
      local.get $ctx
      local.get $saved16
      i64.store offset=16
      local.get $ctx
      f32.const 17.5
      local.get $row_y
      f32.const 17.5
      f32.add
      call $f_world_ui_translate_ctx
      ;; Draw native 25x25 checkbox: lineWidth=4, lineJoin=round, #666666 fill, #333333 stroke
      local.get $ctx
      f32.const 4.0
      f32.store offset=60
      local.get $ctx
      i32.load offset=228
      f32.const 4.0
      call $f0411_canvas_setLineWidth
      local.get $ctx
      i32.load8_u offset=56
      i32.const 1
      i32.ne
      if $set_join
        local.get $ctx
        i32.const 1
        i32.store8 offset=56
        local.get $ctx
        i32.load offset=228
        i32.const 1
        call $f0428_canvas_setLineJoin
      end
      local.get $ctx
      i32.load offset=228
      call $f0376_canvas_beginPath
      local.get $ctx
      call $f0368_syncCanvasTransform
      local.get $ctx
      i32.load offset=228
      f32.const -12.5
      f32.const -12.5
      f32.const 25.0
      f32.const 25.0
      call $f0449_canvas_rect
      local.get $ctx
      local.get $frame
      i32.const 464
      i32.add
      call $f0374_applyFillColor
      local.get $ctx
      local.get $frame
      i32.const 468
      i32.add
      call $f0407_applyStrokeColor
      local.get $ctx
      i32.load offset=228
      call $f0391_canvas_fill
      local.get $ctx
      call $f0368_syncCanvasTransform
      local.get $ctx
      i32.load offset=228
      call $f0414_canvas_stroke
      ;; Draw inner animated #dddddd square (20 * anim)
      local.get $anim
      f32.const 0.005
      f32.gt
      if $draw_inner
        local.get $anim
        f32.const 20.0
        f32.mul
        local.tee $inner
        f32.const -0.5
        f32.mul
        local.set $half
        local.get $ctx
        i32.load offset=228
        call $f0376_canvas_beginPath
        local.get $ctx
        call $f0368_syncCanvasTransform
        local.get $ctx
        i32.load offset=228
        local.get $half
        local.get $half
        local.get $inner
        local.get $inner
        call $f0449_canvas_rect
        local.get $ctx
        local.get $frame
        i32.const 472
        i32.add
        call $f0374_applyFillColor
        local.get $ctx
        i32.load offset=228
        call $f0391_canvas_fill
      end
      ;; Measure label width so full checkbox + label row is clickable (native UX improvement)
      local.get $st
      call $f0389_measureTextWidthCached
      local.set $text_w
      ;; Register native hit-box covering checkbox (-12.5..12.5) and label (22.5..22.5+text_w+8)
      local.get $ctx
      local.get $ctrl
      local.get $frame
      f32.const -14.5
      f32.const -14.5
      f32.const 42.0
      local.get $text_w
      f32.add
      f32.const 29.0
      call $f_world_ui_register_rect_control
      ;; Record screen-space bounds in bridge + 64 + i * 20 for E2E/inspection
      local.get $ctx
      f32.load offset=0
      local.set $m_a
      local.get $ctx
      f32.load offset=12
      local.set $m_d
      local.get $ctx
      f32.load offset=16
      local.set $m_e
      local.get $ctx
      f32.load offset=20
      local.set $m_f
      local.get $bridge
      i32.const 64
      i32.add
      local.get $i
      i32.const 20
      i32.mul
      i32.add
      local.tee $bptr
      local.get $m_e
      f32.const 14.5
      local.get $m_a
      f32.mul
      f32.sub
      f32.store offset=0
      local.get $bptr
      local.get $m_f
      f32.const 14.5
      local.get $m_d
      f32.mul
      f32.sub
      f32.store offset=4
      local.get $bptr
      local.get $m_e
      f32.const 27.5
      local.get $text_w
      f32.add
      local.get $m_a
      f32.mul
      f32.add
      f32.store offset=8
      local.get $bptr
      local.get $m_f
      f32.const 14.5
      local.get $m_d
      f32.mul
      f32.add
      f32.store offset=12
      local.get $bptr
      f32.const 1.0
      f32.store offset=16
      ;; Translate to label origin: restore base transform, then (40.0, row_y + 6.3)
      ;; (native: checkbox col = 35, spacer = 5 -> x=40; text height = 16*1.4 = 22.4 -> centered in 35 => y + (35-22.4)/2 = y + 6.3)
      local.get $ctx
      local.get $saved0
      i64.store offset=0
      local.get $ctx
      local.get $saved8
      i64.store offset=8
      local.get $ctx
      local.get $saved16
      i64.store offset=16
      local.get $ctx
      f32.const 40.0
      local.get $row_y
      f32.const 6.3
      f32.add
      call $f_world_ui_translate_ctx
      local.get $st
      local.get $ctx
      call $f0401_drawStyledText
      local.get $i
      i32.const 1
      i32.add
      local.tee $i
      i32.const 2
      i32.lt_u
      br_if $row_loop
    end
    ;; Restore original canvas transform
    local.get $ctx
    local.get $saved0
    i64.store offset=0
    local.get $ctx
    local.get $saved8
    i64.store offset=8
    local.get $ctx
    local.get $saved16
    i64.store offset=16
    local.get $ctx
    i32.const 1
    i32.store8 offset=48
    local.get $frame
    i32.const 512
    i32.add
    global.set $g0)
  ;; Draws the 5 native Talents preset buttons ("1".."5") directly beneath the red X close button
  ;; inside the Talents panel, using native $f0470_drawRoundedControl, $f0401_drawStyledText,
  ;; native hover/left/right/shift+left/alt+right input, and native dark rounded tooltip.
  ;; Called right after $f0759_fillMirroredCrossMarker while $ctx origin is at the top-left of X!
  (func $f_world_draw_talent_preset_buttons (type $t18) (param $ctx i32) (param $close_size f32)
    (local $bridge i32) (local $frame i32) (local $slot i32) (local $ctrl i32) (local $st i32)
    (local $btn_y f32) (local $step_y f32) (local $gap_top f32) (local $gap_btn f32)
    (local $saved0 i64) (local $saved8 i64) (local $saved16 i64)
    (local $saved_mask i32) (local $active_slot i32) (local $is_saved i32) (local $is_active i32)
    (local $frame_id i32) (local $hovered_slot i32) (local $hovered_y f32)
    (local $digit_w f32) (local $digit_x f32) (local $digit_y f32) (local $font_size f32)
    (local $tip_title_st i32) (local $tip_sub_st i32) (local $w1 f32) (local $w2 f32)
    (local $tip_w f32) (local $tip_h f32) (local $tip_x f32) (local $tip_y f32)
    (local $prev_alpha f64) (local $m_a f32) (local $m_d f32) (local $m_e f32) (local $m_f f32) (local $bptr i32)
    call $f_world_ui_bridge_ptr
    local.set $bridge
    local.get $bridge
    call $f_world_ui_sync_strings
    local.get $bridge
    i32.const 1
    i32.store8 offset=22
    local.get $bridge
    i32.load8_u offset=10
    local.set $active_slot
    local.get $bridge
    i32.load8_u offset=11
    local.set $saved_mask
    i32.const 5438104
    i32.load
    local.set $frame_id
    i32.const -1
    local.set $hovered_slot
    ;; Save current transform (which has origin at top-left of the red X close button)
    local.get $ctx
    i64.load offset=0
    local.set $saved0
    local.get $ctx
    i64.load offset=8
    local.set $saved8
    local.get $ctx
    i64.load offset=16
    local.set $saved16
    ;; Geometry matching native X button ($close_size is 25 on desktop, 50 on mobile):
    ;; gap below X = close_size * 0.36 (9 on desktop), gap between buttons = close_size * 0.32 (8 on desktop)
    local.get $close_size
    f32.const 0.36
    f32.mul
    local.set $gap_top
    local.get $close_size
    f32.const 0.32
    f32.mul
    local.set $gap_btn
    local.get $close_size
    local.get $gap_btn
    f32.add
    local.set $step_y
    ;; Digit font size = close_size * 0.56 (14 on desktop, 28 on mobile)
    local.get $close_size
    f32.const 0.56
    f32.mul
    local.set $font_size
    global.get $g0
    i32.const 64
    i32.sub
    local.tee $frame
    global.set $g0
    i32.const 0
    local.set $slot
    loop $btn_loop
      local.get $close_size
      local.get $gap_top
      f32.add
      local.get $slot
      f32.convert_i32_u
      local.get $step_y
      f32.mul
      f32.add
      local.set $btn_y
      ;; Control = bridge + 5376 + slot * 640
      local.get $bridge
      i32.const 5376
      i32.add
      local.get $slot
      i32.const 640
      i32.mul
      i32.add
      local.set $ctrl
      local.get $saved_mask
      local.get $slot
      i32.shr_u
      i32.const 1
      i32.and
      local.set $is_saved
      local.get $is_saved
      local.get $active_slot
      local.get $slot
      i32.eq
      i32.and
      local.set $is_active
      ;; Check native left-click / tap event from previous frame's hit-test (no right-click, no hover tooltip)
      local.get $ctrl
      i32.load offset=448
      local.get $frame_id
      i32.eq
      if $ctrl_cur_frame
        ;; Left click (mouseUp +440 or touchTap +512)
        local.get $ctrl
        i32.load8_u offset=440
        local.get $ctrl
        i32.load offset=512
        i32.or
        if $left_clicked
          local.get $bridge
          i32.const 1 ;; left click = switch/activate slot
          i32.store8 offset=20
          local.get $bridge
          local.get $slot
          i32.store8 offset=21
          local.get $bridge
          local.get $bridge
          i32.load offset=16
          i32.const 1
          i32.add
          i32.store offset=16
        end
      end
      ;; Pick native florr.io blue button RGB (stored at frame+0):
      ;; active: #518fc5 (81, 143, 197), normal: #5a9fdb (90, 159, 219)
      ;; ($f0470_drawRoundedControl automatically brightens on hover and darkens the border!)
      local.get $is_active
      if $color_active
        local.get $frame
        i32.const 81
        i32.store8 offset=0
        local.get $frame
        i32.const 143
        i32.store8 offset=1
        local.get $frame
        i32.const 197
        i32.store8 offset=2
      else
        local.get $frame
        i32.const 90
        i32.store8 offset=0
        local.get $frame
        i32.const 159
        i32.store8 offset=1
        local.get $frame
        i32.const 219
        i32.store8 offset=2
      end
      ;; Restore transform to X top-left and draw rounded button + register hit path via native $f0470_drawRoundedControl
      local.get $ctx
      local.get $saved0
      i64.store offset=0
      local.get $ctx
      local.get $saved8
      i64.store offset=8
      local.get $ctx
      local.get $saved16
      i64.store offset=16
      local.get $ctx
      i32.const 1
      i32.store8 offset=48
      local.get $ctx
      local.get $ctrl
      local.get $frame
      f32.const 4.0 ;; border width (same as X)
      f32.const 4.0 ;; corner radius (same as X)
      f32.const 0.0
      local.get $btn_y
      local.get $close_size
      local.get $close_size
      i32.const 1   ;; register native UiControl hit path
      i32.const 0   ;; not forced-pressed
      call $f0470_drawRoundedControl
      ;; Record screen-space bounds in bridge + 112 + slot * 20 for E2E/inspection
      local.get $ctx
      f32.load offset=0
      local.set $m_a
      local.get $ctx
      f32.load offset=12
      local.set $m_d
      local.get $ctx
      f32.load offset=16
      local.set $m_e
      local.get $ctx
      f32.load offset=20
      local.set $m_f
      local.get $bridge
      i32.const 112
      i32.add
      local.get $slot
      i32.const 20
      i32.mul
      i32.add
      local.tee $bptr
      local.get $m_e
      f32.store offset=0
      local.get $bptr
      local.get $m_f
      local.get $btn_y
      local.get $m_d
      f32.mul
      f32.add
      f32.store offset=4
      local.get $bptr
      local.get $m_e
      local.get $close_size
      local.get $m_a
      f32.mul
      f32.add
      f32.store offset=8
      local.get $bptr
      local.get $m_f
      local.get $btn_y
      local.get $close_size
      f32.add
      local.get $m_d
      f32.mul
      f32.add
      f32.store offset=12
      local.get $bptr
      f32.const 1.0
      f32.store offset=16
      ;; Update digit StyledText font size & fill color (active=#ffdf48, saved=#ffffff, empty=#dceeff)
      local.get $bridge
      i32.const 8832
      i32.add
      local.get $slot
      i32.const 64
      i32.mul
      i32.add
      local.set $st
      local.get $st
      f32.load offset=44
      local.get $font_size
      f32.ne
      if $resize_digit
        local.get $st
        local.get $font_size
        f32.store offset=44
        local.get $st
        i32.const 0
        i32.store8 offset=4 ;; invalidate cached width
      end
      local.get $is_active
      if $digit_gold
        local.get $st
        i32.const 255
        i32.store8 offset=32
        local.get $st
        i32.const 223
        i32.store8 offset=33
        local.get $st
        i32.const 72
        i32.store8 offset=34
      else
        local.get $is_saved
        if $digit_white
          local.get $st
          i32.const 255
          i32.store8 offset=32
          local.get $st
          i32.const 255
          i32.store8 offset=33
          local.get $st
          i32.const 255
          i32.store8 offset=34
        else
          local.get $st
          i32.const 220
          i32.store8 offset=32
          local.get $st
          i32.const 238
          i32.store8 offset=33
          local.get $st
          i32.const 255
          i32.store8 offset=34
        end
      end
      ;; Center digit StyledText inside button (0, btn_y, close_size, close_size)
      ;; Note: $f0401_drawStyledText adds f32(trunc(fontSize * 0.12 * 2.0) << 1) stroke padding.
      local.get $st
      call $f0389_measureTextWidthCached
      local.get $font_size
      f32.const 0x1.eb851ep-4 (;=0.12;)
      f32.mul
      f32.const 2.0
      f32.mul
      i32.trunc_f32_s
      i32.const 1
      i32.shl
      f32.convert_i32_s
      f32.add
      local.set $digit_w
      local.get $close_size
      local.get $digit_w
      f32.sub
      f32.const 0.5
      f32.mul
      local.set $digit_x
      local.get $btn_y
      local.get $close_size
      local.get $font_size
      f32.const 1.4
      f32.mul
      f32.sub
      f32.const 0.5
      f32.mul
      f32.add
      local.set $digit_y
      local.get $ctx
      local.get $digit_x
      local.get $digit_y
      call $f_world_ui_translate_ctx
      local.get $st
      local.get $ctx
      call $f0401_drawStyledText
      local.get $slot
      i32.const 1
      i32.add
      local.tee $slot
      i32.const 5
      i32.lt_u
      br_if $btn_loop
    end
    ;; Clear hovered slot (no hover tooltip on talent preset buttons)
    local.get $bridge
    i32.const -1
    i32.store offset=52
    ;; Restore original transform cleanly
    local.get $ctx
    local.get $saved0
    i64.store offset=0
    local.get $ctx
    local.get $saved8
    i64.store offset=8
    local.get $ctx
    local.get $saved16
    i64.store offset=16
    local.get $ctx
    i32.const 1
    i32.store8 offset=48
    local.get $frame
    i32.const 64
    i32.add
    global.set $g0)
  ;; Assign a UTF-8 C-string to an existing native StyledText (+4 widthValid, +16 spriteValid,
  ;; +20 libc++ SSO std::string) only when bytes differ so native sprite caching stays hot.
  (func $f_world_assign_styled_text_cstr (type $t0) (param $st i32) (param $cstr i32)
    (local $new_len i32) (local $is_long i32) (local $cur_len i32) (local $cur_ptr i32)
    i32.const 0
    local.set $new_len
    block $len_done
      loop $len_loop
        local.get $new_len
        i32.const 250
        i32.ge_u
        br_if $len_done
        local.get $cstr
        local.get $new_len
        i32.add
        i32.load8_u
        i32.eqz
        br_if $len_done
        local.get $new_len
        i32.const 1
        i32.add
        local.set $new_len
        br $len_loop
      end
    end
    local.get $st
    i32.load8_s offset=31
    i32.const 0
    i32.lt_s
    local.tee $is_long
    if $long_str
      local.get $st
      i32.load offset=24
      local.set $cur_len
      local.get $st
      i32.load offset=20
      local.set $cur_ptr
    else
      local.get $st
      i32.load8_u offset=31
      local.set $cur_len
      local.get $st
      i32.const 20
      i32.add
      local.set $cur_ptr
    end
    local.get $cur_len
    local.get $new_len
    i32.eq
    if $same_len
      local.get $new_len
      i32.eqz
      if $both_empty
        return
      end
      local.get $cur_ptr
      local.get $cstr
      local.get $new_len
      call $f0378_memcmp
      i32.eqz
      if $identical
        return
      end
    end
    local.get $st
    i32.const 0
    i32.store8 offset=4
    local.get $st
    i32.const 0
    i32.store8 offset=16
    local.get $st
    i32.const 20
    i32.add
    local.get $cstr
    local.get $new_len
    call $f0415_assignStringBytes)
  ;; Copy an existing native StyledText string (+20 SSO std::string) into a C-string buffer.
  (func $f_world_copy_styled_text_cstr (type $t3) (param $st i32) (param $dst i32) (param $max_len i32)
    (local $cur_len i32) (local $cur_ptr i32) (local $copy_len i32)
    local.get $st
    i32.load8_s offset=31
    i32.const 0
    i32.lt_s
    if $long_str
      local.get $st
      i32.load offset=24
      local.set $cur_len
      local.get $st
      i32.load offset=20
      local.set $cur_ptr
    else
      local.get $st
      i32.load8_u offset=31
      local.set $cur_len
      local.get $st
      i32.const 20
      i32.add
      local.set $cur_ptr
    end
    local.get $cur_len
    local.get $max_len
    local.get $cur_len
    local.get $max_len
    i32.lt_u
    select
    local.tee $copy_len
    if $has_bytes
      local.get $dst
      local.get $cur_ptr
      local.get $copy_len
      call $f0365_memcpy
      drop
    end
    local.get $dst
    local.get $copy_len
    i32.add
    i32.const 0
    i32.store8)
  ;; Draw the native "Super Craft" chat filter pill immediately after the 4th native chat
  ;; channel pill (Whisper) using native canvas roundRect, 25x25 checkbox, StyledText, and UiControl.
  ;; Shared fields inside $g_world_ui_bridge_ptr:
  ;;   10240: u8  sc_enabled (default 1)
  ;;   10241: u8  sc_seen (set to 1 each frame pill draws)
  ;;   10244: u32 sc_toggle_seq (bumped by WASM on native click)
  ;;   10248: u32 sc_label_gen (bumped by JS when sc_label_utf8 changes)
  ;;   10252: u32 sc_label_synced_gen
  ;;   10256: f32 sc_anim
  ;;   10264: f64 sc_last_clock
  ;;   10272: u8  sc_anim_init
  ;;   10280..10299: f32[5] sc_pill_rect (left, top, right, bottom, active)
  ;;   10304..10323: f32[5] sc_box_rect  (left, top, right, bottom, active)
  ;;   10368..10431: char[64] sc_label_utf8
  ;;   10432..10495: StyledText sc_label_st (14px #2bffa3)
  ;;   10496..11135: UiControl sc_ctrl (640B)
  (func $f_world_draw_chat_super_craft_pill (type $t46) (param $ctx i32) (param $x_after f32) (param $pill_h f32) (param $max_row_w f32)
    (local $bridge i32) (local $ctrl i32) (local $st i32) (local $frame i32) (local $gen i32)
    (local $ctx_alpha f64) (local $now f64) (local $alpha f64) (local $cur f64) (local $target f64)
    (local $anim f32) (local $inner f32) (local $half f32) (local $text_w f32) (local $pill_w f32)
    (local $pill_x f32) (local $pill_y f32)
    (local $saved0 i64) (local $saved8 i64) (local $saved16 i64)
    (local $m_a f32) (local $m_d f32) (local $m_e f32) (local $m_f f32)
    local.get $ctx
    f64.load offset=168
    local.tee $ctx_alpha
    f64.const 0.01
    f64.le
    if $invisible
      return
    end
    call $f_world_ui_bridge_ptr
    local.set $bridge
    local.get $bridge
    i32.const 1
    i32.store8 offset=10241
    ;; Rebuild Super Craft StyledText when JS updates sc_label_gen (+10248)
    local.get $bridge
    i32.load offset=10248
    local.tee $gen
    local.get $bridge
    i32.load offset=10252
    i32.ne
    if $rebuild_label
      local.get $bridge
      local.get $gen
      i32.store offset=10252
      local.get $bridge
      i32.const 10432
      i32.add
      local.get $bridge
      i32.const 10368
      i32.add
      i32.const 10747691
      f32.const 14.0
      call $f_world_ui_set_styled_text
    end
    local.get $bridge
    i32.const 10496
    i32.add
    local.set $ctrl
    local.get $bridge
    i32.const 10432
    i32.add
    local.set $st
    ;; Handle native checkbox click when chat bar is visible
    block $no_click
      local.get $ctx_alpha
      f64.const 0.1
      f64.le
      br_if $no_click
      local.get $ctrl
      i32.load offset=448
      i32.const 5438104
      i32.load
      i32.ne
      br_if $no_click
      local.get $ctrl
      i32.load8_u offset=440
      local.get $ctrl
      i32.load offset=512
      i32.or
      i32.eqz
      br_if $no_click
      local.get $bridge
      local.get $bridge
      i32.load8_u offset=10240
      i32.const 1
      i32.xor
      i32.store8 offset=10240
      local.get $bridge
      local.get $bridge
      i32.load offset=10244
      i32.const 1
      i32.add
      i32.store offset=10244
    end
    ;; Smooth checkbox fill animation matching native channel pills (-0.0306495 * dt_ms)
    call $f0375_readClock
    local.set $now
    local.get $bridge
    i32.load8_u offset=10272
    if $has_anim_clock
      local.get $now
      local.get $bridge
      f64.load offset=10264
      f64.sub
      f64.const 0.0
      f64.max
      f64.const -0.0306495
      f64.mul
      call $f0392_expm1
      f64.neg
      f64.const 1.0
      f64.min
      local.set $alpha
    else
      local.get $bridge
      i32.const 1
      i32.store8 offset=10272
      f64.const 1.0
      local.set $alpha
    end
    local.get $bridge
    local.get $now
    f64.store offset=10264
    f64.const 1.0
    f64.const 0.0
    local.get $bridge
    i32.load8_u offset=10240
    select
    local.set $target
    local.get $bridge
    f32.load offset=10256
    f64.promote_f32
    local.tee $cur
    local.get $target
    local.get $cur
    f64.sub
    local.get $alpha
    f64.mul
    f64.add
    f32.demote_f64
    local.tee $anim
    local.set $anim
    local.get $bridge
    local.get $anim
    f32.store offset=10256
    ;; Measure label width + 14px stroke padding (6.0), compute pill width & optional narrow-screen wrap
    local.get $st
    call $f0389_measureTextWidthCached
    f32.const 6.0
    f32.add
    local.set $text_w
    f32.const 28.0
    local.get $text_w
    f32.add
    local.set $pill_w
    local.get $x_after
    f32.const 5.0
    f32.add
    local.set $pill_x
    f32.const 0.0
    local.set $pill_y
    local.get $max_row_w
    f32.const 40.0
    f32.gt
    if $check_wrap
      local.get $pill_x
      local.get $pill_w
      f32.add
      local.get $max_row_w
      f32.const 4.0
      f32.sub
      f32.gt
      if $do_wrap
        f32.const 0.0
        local.set $pill_x
        local.get $pill_h
        f32.const 5.0
        f32.add
        f32.neg
        local.set $pill_y
      end
    end
    ;; Save canvas transform and allocate scratch frame
    local.get $ctx
    i64.load offset=0
    local.set $saved0
    local.get $ctx
    i64.load offset=8
    local.set $saved8
    local.get $ctx
    i64.load offset=16
    local.set $saved16
    global.get $g0
    i32.const 512
    i32.sub
    local.tee $frame
    global.set $g0
    ;; Stack RGB colors: [464]=#666666, [468]=#333333, [472]=#dddddd, [476]=#000000
    local.get $frame
    i32.const 6710886
    i32.store offset=464
    local.get $frame
    i32.const 3355443
    i32.store offset=468
    local.get $frame
    i32.const 14540253
    i32.store offset=472
    local.get $frame
    i32.const 0
    i32.store offset=476
    ;; Translate to pill top-left (pill_x, pill_y)
    local.get $ctx
    local.get $pill_x
    local.get $pill_y
    call $f_world_ui_translate_ctx
    ;; Record screen-space pill bounds in bridge + 10280
    local.get $ctx
    f32.load offset=0
    local.set $m_a
    local.get $ctx
    f32.load offset=12
    local.set $m_d
    local.get $ctx
    f32.load offset=16
    local.set $m_e
    local.get $ctx
    f32.load offset=20
    local.set $m_f
    local.get $bridge
    local.get $m_e
    f32.store offset=10280
    local.get $bridge
    local.get $m_f
    f32.store offset=10284
    local.get $bridge
    local.get $m_e
    local.get $pill_w
    local.get $m_a
    f32.mul
    f32.add
    f32.store offset=10288
    local.get $bridge
    local.get $m_f
    local.get $pill_h
    local.get $m_d
    f32.mul
    f32.add
    f32.store offset=10292
    local.get $bridge
    f32.const 1.0
    f32.store offset=10296
    ;; Draw translucent dark pill background matching native Local/Squad/Guild/Whisper (alpha 76/255, r=3)
    local.get $ctx
    local.get $ctx_alpha
    f64.const 0.2980392156862745
    f64.mul
    local.tee $alpha
    f64.store offset=168
    local.get $ctx
    i32.load offset=228
    local.get $alpha
    f32.demote_f64
    call $f0390_canvas_setGlobalAlpha
    local.get $ctx
    local.get $frame
    i32.const 476
    i32.add
    call $f0374_applyFillColor
    local.get $ctx
    i32.load offset=228
    call $f0376_canvas_beginPath
    local.get $ctx
    call $f0368_syncCanvasTransform
    local.get $ctx
    i32.load offset=228
    f32.const 0.0
    f32.const 0.0
    local.get $pill_w
    local.get $pill_h
    f32.const 3.0
    f32.const 3.0
    f32.const 3.0
    f32.const 3.0
    call $f0548_canvas_roundRect
    local.get $ctx
    i32.load offset=228
    call $f0391_canvas_fill
    ;; Restore globalAlpha
    local.get $ctx
    local.get $ctx_alpha
    f64.store offset=168
    local.get $ctx
    i32.load offset=228
    local.get $ctx_alpha
    f32.demote_f64
    call $f0390_canvas_setGlobalAlpha
    ;; Draw native 25x25 checkbox scaled by 4/7 (0.571429) centered at (12.0, pill_h * 0.5)
    local.get $ctx
    f32.const 12.0
    local.get $pill_h
    f32.const 0.5
    f32.mul
    call $f_world_ui_translate_ctx
    local.get $ctx
    local.get $ctx
    f32.load offset=0
    f32.const 0x1.24924ap-1 (;=0.571429;)
    f32.mul
    f32.store offset=0
    local.get $ctx
    local.get $ctx
    f32.load offset=4
    f32.const 0x1.24924ap-1 (;=0.571429;)
    f32.mul
    f32.store offset=4
    local.get $ctx
    local.get $ctx
    f32.load offset=8
    f32.const 0x1.24924ap-1 (;=0.571429;)
    f32.mul
    f32.store offset=8
    local.get $ctx
    local.get $ctx
    f32.load offset=12
    f32.const 0x1.24924ap-1 (;=0.571429;)
    f32.mul
    f32.store offset=12
    local.get $ctx
    i32.const 1
    i32.store8 offset=48
    local.get $ctx
    f32.const 4.0
    f32.store offset=60
    local.get $ctx
    i32.load offset=228
    f32.const 4.0
    call $f0411_canvas_setLineWidth
    local.get $ctx
    i32.load8_u offset=56
    i32.const 1
    i32.ne
    if $sc_set_join
      local.get $ctx
      i32.const 1
      i32.store8 offset=56
      local.get $ctx
      i32.load offset=228
      i32.const 1
      call $f0428_canvas_setLineJoin
    end
    local.get $ctx
    i32.load offset=228
    call $f0376_canvas_beginPath
    local.get $ctx
    call $f0368_syncCanvasTransform
    local.get $ctx
    i32.load offset=228
    f32.const -12.5
    f32.const -12.5
    f32.const 25.0
    f32.const 25.0
    call $f0449_canvas_rect
    local.get $ctx
    local.get $frame
    i32.const 464
    i32.add
    call $f0374_applyFillColor
    local.get $ctx
    local.get $frame
    i32.const 468
    i32.add
    call $f0407_applyStrokeColor
    local.get $ctx
    i32.load offset=228
    call $f0391_canvas_fill
    local.get $ctx
    call $f0368_syncCanvasTransform
    local.get $ctx
    i32.load offset=228
    call $f0414_canvas_stroke
    local.get $anim
    f32.const 0.005
    f32.gt
    if $sc_draw_inner
      local.get $anim
      f32.const 20.0
      f32.mul
      local.tee $inner
      f32.const -0.5
      f32.mul
      local.set $half
      local.get $ctx
      i32.load offset=228
      call $f0376_canvas_beginPath
      local.get $ctx
      call $f0368_syncCanvasTransform
      local.get $ctx
      i32.load offset=228
      local.get $half
      local.get $half
      local.get $inner
      local.get $inner
      call $f0449_canvas_rect
      local.get $ctx
      local.get $frame
      i32.const 472
      i32.add
      call $f0374_applyFillColor
      local.get $ctx
      i32.load offset=228
      call $f0391_canvas_fill
    end
    ;; Register native checkbox hit rect (-12.5, -12.5, 25, 25) matching Local/Squad/Guild/Whisper
    local.get $ctx_alpha
    f64.const 0.1
    f64.gt
    if $reg_sc_ctrl
      local.get $ctx
      local.get $ctrl
      local.get $frame
      f32.const -12.5
      f32.const -12.5
      f32.const 25.0
      f32.const 25.0
      call $f_world_ui_register_rect_control
    end
    ;; Record screen-space checkbox bounds in bridge + 10304
    local.get $ctx
    f32.load offset=0
    local.set $m_a
    local.get $ctx
    f32.load offset=12
    local.set $m_d
    local.get $ctx
    f32.load offset=16
    local.set $m_e
    local.get $ctx
    f32.load offset=20
    local.set $m_f
    local.get $bridge
    local.get $m_e
    f32.const 12.5
    local.get $m_a
    f32.mul
    f32.sub
    f32.store offset=10304
    local.get $bridge
    local.get $m_f
    f32.const 12.5
    local.get $m_d
    f32.mul
    f32.sub
    f32.store offset=10308
    local.get $bridge
    local.get $m_e
    f32.const 12.5
    local.get $m_a
    f32.mul
    f32.add
    f32.store offset=10312
    local.get $bridge
    local.get $m_f
    f32.const 12.5
    local.get $m_d
    f32.mul
    f32.add
    f32.store offset=10316
    local.get $bridge
    f32.const 1.0
    f32.store offset=10320
    ;; Restore base transform, translate to label origin inside pill, and draw Super Craft StyledText
    local.get $ctx
    local.get $saved0
    i64.store offset=0
    local.get $ctx
    local.get $saved8
    i64.store offset=8
    local.get $ctx
    local.get $saved16
    i64.store offset=16
    local.get $ctx
    local.get $pill_x
    f32.const 24.0
    f32.add
    local.get $pill_y
    local.get $pill_h
    f32.const 19.6
    f32.sub
    f32.const 0.5
    f32.mul
    f32.add
    call $f_world_ui_translate_ctx
    local.get $st
    local.get $ctx
    call $f0401_drawStyledText
    ;; Restore original canvas transform cleanly
    local.get $ctx
    local.get $saved0
    i64.store offset=0
    local.get $ctx
    local.get $saved8
    i64.store offset=8
    local.get $ctx
    local.get $saved16
    i64.store offset=16
    local.get $ctx
    i32.const 1
    i32.store8 offset=48
    local.get $frame
    i32.const 512
    i32.add
    global.set $g0)
  ;; Squad Join / Merge popup native text bridge (inside $g_world_ui_bridge_ptr):
  ;;   11264: u8  sq_override_active (set to 1 by JS for Join/Merge requests, 0 for normal invites)
  ;;   11276: u8  sq_backup_state (0=clean, 2=overridden & original backed up)
  ;;   11328..11455: char[128] sq_title_utf8
  ;;   11456..11711: char[256] sq_sub_utf8
  ;;   11712..11839: char[128] sq_btn_utf8
  ;;   11840..11967: char[128] sq_orig_title_utf8 (WASM backup)
  ;;   11968..12095: char[128] sq_orig_btn_utf8   (WASM backup)
  ;;   12096..12223: char[128] sq_sender_utf8     (raw sender captured by WASM)
  ;;   12224: u32 sq_sender_len
  ;;   12228: u32 sq_sender_seq (bumped whenever sender changes)
  (func $f_world_squad_popup_set_sender (type $t4) (param $ptr i32) (param $len i32) (result i32)
    (local $bridge i32) (local $clamped i32) (local $same i32)
    call $f_world_ui_bridge_ptr
    local.set $bridge
    local.get $len
    i32.const 126
    local.get $len
    i32.const 126
    i32.lt_u
    select
    local.set $clamped
    i32.const 0
    local.set $same
    local.get $bridge
    i32.load offset=12224
    local.get $clamped
    i32.eq
    if $check_bytes
      local.get $clamped
      i32.eqz
      if $empty_same
        i32.const 1
        local.set $same
      else
        local.get $bridge
        i32.const 12096
        i32.add
        local.get $ptr
        local.get $clamped
        call $f0378_memcmp
        i32.eqz
        local.set $same
      end
    end
    local.get $same
    i32.eqz
    if $sender_changed
      local.get $clamped
      if $has_sender_bytes
        local.get $bridge
        i32.const 12096
        i32.add
        local.get $ptr
        local.get $clamped
        call $f0365_memcpy
        drop
      end
      local.get $bridge
      i32.const 12096
      i32.add
      local.get $clamped
      i32.add
      i32.const 0
      i32.store8
      local.get $bridge
      local.get $clamped
      i32.store offset=12224
      ;; Clear stale override when a new sender arrives
      local.get $bridge
      i32.const 0
      i32.store8 offset=11264
      local.get $bridge
      local.get $bridge
      i32.load offset=12228
      i32.const 1
      i32.add
      i32.store offset=12228
    end
    local.get $bridge
    i32.load8_u offset=11264)
  (func $f_world_squad_popup_sync (type $t11)
    (local $bridge i32) (local $backup i32)
    call $f_world_ui_bridge_ptr
    local.set $bridge
    local.get $bridge
    i32.load8_u offset=11276
    local.set $backup
    local.get $bridge
    i32.load8_u offset=11264
    if $apply_override
      local.get $backup
      i32.eqz
      if $save_orig
        i32.const 5483624
        local.get $bridge
        i32.const 11840
        i32.add
        i32.const 126
        call $f_world_copy_styled_text_cstr
        ;; 5484336 is a MeasuredStyledText wrapper whose embedded StyledText starts at +4 (5484340).
        i32.const 5484340
        local.get $bridge
        i32.const 11968
        i32.add
        i32.const 126
        call $f_world_copy_styled_text_cstr
      end
      local.get $bridge
      i32.load8_u offset=11328
      if $has_title
        i32.const 5483624
        local.get $bridge
        i32.const 11328
        i32.add
        call $f_world_assign_styled_text_cstr
      end
      local.get $bridge
      i32.load8_u offset=11456
      if $has_sub
        i32.const 5482836
        local.get $bridge
        i32.const 11456
        i32.add
        call $f_world_assign_styled_text_cstr
      end
      local.get $bridge
      i32.load8_u offset=11712
      if $has_btn
        i32.const 5484340
        local.get $bridge
        i32.const 11712
        i32.add
        call $f_world_assign_styled_text_cstr
      end
      local.get $bridge
      i32.const 2
      i32.store8 offset=11276
    else
      local.get $backup
      i32.const 2
      i32.eq
      if $restore_orig
        local.get $bridge
        i32.load8_u offset=11840
        if $rest_title
          i32.const 5483624
          local.get $bridge
          i32.const 11840
          i32.add
          call $f_world_assign_styled_text_cstr
        end
        local.get $bridge
        i32.load8_u offset=11968
        if $rest_btn
          i32.const 5484340
          local.get $bridge
          i32.const 11968
          i32.add
          call $f_world_assign_styled_text_cstr
        end
        local.get $bridge
        i32.const 0
        i32.store8 offset=11276
      end
    end)
  ;; Native Guild Officer & Members (N/200) bridge (total 135168 bytes):
  ;;   0..3:     u32 magic = 0x57474C44 ('WGLD')
  ;;   4..7:     u32 version = 1
  ;;   8:        u8  loaded (1 when guild-ui state is populated)
  ;;   9:        u8  viewer_is_leader
  ;;   10:       u8  officer_count
  ;;   11:       u8  max_officers (default 10)
  ;;   12..15:   u32 click_seq (bumped by WASM on native Officer button click)
  ;;   16..19:   i32 clicked_slot (0..199)
  ;;   20:       u8  clicked_promote (1=promote, 0=demote)
  ;;   24..27:   u32 strings_gen (bumped by JS on localized string update)
  ;;   28..31:   u32 strings_synced_gen
  ;;   32..35:   u32 last_guild_ptr (live active guild struct ptr written by WASM)
  ;;   36..39:   u32 panel_seen_frame (i32[5438104] written by WASM while Guild panel draws)
  ;;   40..43:   u32 guild_member_count (i32[6223616] written by WASM)
  ;;   256..319: char[64]  officer_badge_utf8  (e.g. "(Officer)")
  ;;   320..383: char[64]  officer_btn_utf8    (e.g. "Officer")
  ;;   384..511: char[128] members_header_utf8 (e.g. "Members (150/200)")
  ;;   512..711: u8[200]   slot_role (0=none, 1=leader, 2=officer badge, 3=officer btn gold, 4=member btn teal/gray)
  ;;   768..831: StyledText officer_badge_st   (14px white)
  ;;   832..895: StyledText officer_btn_on_st  (12px white)
  ;;   896..959: StyledText officer_btn_off_st (12px #d8d8d8)
  ;;   1024..129023:   200 x 640-byte native UiControl instances
  ;;   129024..133023: 200 x 20-byte button screen bounds (f32 l,t,r,b + i32 seen_frame)
  (func $f_world_guild_bridge_ptr (type $t8) (result i32)
    (local $ptr i32) (local $i i32)
    global.get $g_world_guild_bridge_ptr
    local.tee $ptr
    if $ready
      local.get $ptr
      return
    end
    i32.const 135168
    call $f0369_malloc
    local.tee $ptr
    i32.const 0
    i32.const 135168
    call $f0396_memset
    drop
    local.get $ptr
    i32.const 1464290372
    i32.store offset=0
    local.get $ptr
    i32.const 1
    i32.store offset=4
    local.get $ptr
    i32.const 10
    i32.store8 offset=11
    ;; Initialize 200 native UiControl instances for Officer toggle buttons
    i32.const 0
    local.set $i
    loop $init_gctrls
      local.get $ptr
      i32.const 1024
      i32.add
      local.get $i
      i32.const 640
      i32.mul
      i32.add
      call $f_world_ui_init_control
      local.get $i
      i32.const 1
      i32.add
      local.tee $i
      i32.const 200
      i32.lt_u
      br_if $init_gctrls
    end
    ;; Default "(Officer)" (+256) and "Officer" (+320)
    local.get $ptr
    i32.const 1717980968
    i32.store offset=256
    local.get $ptr
    i32.const 1919247209
    i32.store offset=260
    local.get $ptr
    i32.const 41
    i32.store16 offset=264
    local.get $ptr
    i32.const 1768318543
    i32.store offset=320
    local.get $ptr
    i32.const 7497059
    i32.store offset=324
    local.get $ptr
    i32.const 768
    i32.add
    local.get $ptr
    i32.const 256
    i32.add
    i32.const 16777215
    f32.const 14.0
    call $f_world_ui_set_styled_text
    local.get $ptr
    i32.const 832
    i32.add
    local.get $ptr
    i32.const 320
    i32.add
    i32.const 16777215
    f32.const 12.0
    call $f_world_ui_set_styled_text
    local.get $ptr
    i32.const 896
    i32.add
    local.get $ptr
    i32.const 320
    i32.add
    i32.const 14211288
    f32.const 12.0
    call $f_world_ui_set_styled_text
    local.get $ptr
    global.set $g_world_guild_bridge_ptr
    local.get $ptr)
  (func $f_world_guild_sync_strings (type $t1) (param $bridge i32)
    (local $gen i32)
    local.get $bridge
    i32.load offset=24
    local.tee $gen
    local.get $bridge
    i32.load offset=28
    i32.eq
    if $up_to_date
      return
    end
    local.get $bridge
    local.get $gen
    i32.store offset=28
    local.get $bridge
    i32.const 768
    i32.add
    local.get $bridge
    i32.const 256
    i32.add
    i32.const 16777215
    f32.const 14.0
    call $f_world_ui_set_styled_text
    local.get $bridge
    i32.const 832
    i32.add
    local.get $bridge
    i32.const 320
    i32.add
    i32.const 16777215
    f32.const 12.0
    call $f_world_ui_set_styled_text
    local.get $bridge
    i32.const 896
    i32.add
    local.get $bridge
    i32.const 320
    i32.add
    i32.const 14211288
    f32.const 12.0
    call $f_world_ui_set_styled_text)
  (func $f_world_guild_apply_members_header (type $t2) (param $guild_ptr i32) (result i32)
    (local $bridge i32)
    call $f_world_guild_bridge_ptr
    local.set $bridge
    local.get $bridge
    local.get $guild_ptr
    i32.store offset=32
    local.get $bridge
    i32.const 5438104
    i32.load
    i32.store offset=36
    local.get $bridge
    i32.const 6223616
    i32.load
    i32.store offset=40
    local.get $bridge
    i32.load8_u offset=8
    if $loaded
      local.get $bridge
      i32.load8_u offset=384
      if $has_header
        i32.const 5990684
        local.get $bridge
        i32.const 384
        i32.add
        call $f_world_assign_styled_text_cstr
        i32.const 1
        return
      end
    end
    i32.const 0)
  (func $f_world_draw_guild_role_col (type $t3) (param $ctx i32) (param $row i32) (param $col_entry i32)
    (local $guild_mgr i32) (local $guild i32) (local $bridge i32) (local $frame_id i32)
    (local $slot i32) (local $role i32) (local $can_toggle i32) (local $ctrl i32) (local $st i32)
    (local $frame i32) (local $bptr i32)
    (local $col_w f32) (local $col_h f32) (local $text_w f32) (local $btn_w f32)
    (local $btn_x f32) (local $btn_y f32)
    (local $saved0 i64) (local $saved8 i64) (local $saved16 i64)
    (local $m_a f32) (local $m_d f32) (local $m_e f32) (local $m_f f32)
    i32.const 5440332
    i32.load8_u
    i32.eqz
    if $no_world
      return
    end
    i32.const 5440336
    local.tee $guild_mgr
    i32.load offset=1036
    i32.eqz
    if $no_guild_cnt
      return
    end
    local.get $guild_mgr
    i32.load offset=1044
    i32.load
    local.tee $guild
    i32.eqz
    if $no_guild_ptr
      return
    end
    local.get $row
    i32.load offset=152
    local.tee $slot
    i32.const 200
    i32.ge_u
    if $bad_slot
      return
    end
    call $f_world_guild_bridge_ptr
    local.set $bridge
    i32.const 5438104
    i32.load
    local.set $frame_id
    local.get $bridge
    local.get $guild
    i32.store offset=32
    local.get $bridge
    local.get $frame_id
    i32.store offset=36
    ;; Determine member role: prefer authoritative guild-ui bridge once loaded, fallback to WS leader bit
    local.get $bridge
    i32.load8_u offset=8
    if $use_bridge
      local.get $bridge
      i32.const 512
      i32.add
      local.get $slot
      i32.add
      i32.load8_u
      local.set $role
    else
      local.get $guild
      local.get $slot
      i32.const 1
      call $f_world_guild_slot_base
      i32.const 2444
      i32.add
      i32.load8_u
      i32.const 2
      i32.and
      i32.const 0
      i32.ne
      local.set $role
    end
    local.get $role
    i32.eqz
    if $role_empty
      return
    end
    ;; Save canvas transform
    local.get $ctx
    i64.load offset=0
    local.set $saved0
    local.get $ctx
    i64.load offset=8
    local.set $saved8
    local.get $ctx
    i64.load offset=16
    local.set $saved16
    ;; role 1: actual Leader -> native (Leader) StyledText
    local.get $role
    i32.const 1
    i32.eq
    if $draw_leader
      local.get $row
      i32.const 160
      i32.add
      local.get $ctx
      call $f0401_drawStyledText
      local.get $ctx
      local.get $saved0
      i64.store offset=0
      local.get $ctx
      local.get $saved8
      i64.store offset=8
      local.get $ctx
      local.get $saved16
      i64.store offset=16
      local.get $ctx
      i32.const 1
      i32.store8 offset=48
      return
    end
    local.get $bridge
    call $f_world_guild_sync_strings
    local.get $col_entry
    f32.load offset=40
    local.set $col_w
    local.get $col_entry
    f32.load offset=44
    local.set $col_h
    ;; role 2: Officer badge for non-leader viewer (or sub-guild officer)
    local.get $role
    i32.const 2
    i32.eq
    if $draw_officer_badge
      local.get $bridge
      i32.const 768
      i32.add
      local.tee $st
      call $f0389_measureTextWidthCached
      f32.const 6.0
      f32.add
      local.set $text_w
      local.get $ctx
      local.get $col_w
      local.get $text_w
      f32.sub
      f32.const 0.5
      f32.mul
      f32.const 0.0
      call $f_world_ui_translate_ctx
      local.get $st
      local.get $ctx
      call $f0401_drawStyledText
      local.get $ctx
      local.get $saved0
      i64.store offset=0
      local.get $ctx
      local.get $saved8
      i64.store offset=8
      local.get $ctx
      local.get $saved16
      i64.store offset=16
      local.get $ctx
      i32.const 1
      i32.store8 offset=48
      return
    end
    ;; role 3 (Officer, gold) or role 4 (regular member, teal/gray) -> native Officer toggle button
    local.get $role
    i32.const 3
    i32.eq
    local.get $bridge
    i32.load8_u offset=10
    local.get $bridge
    i32.load8_u offset=11
    i32.lt_u
    i32.or
    local.set $can_toggle
    local.get $bridge
    i32.const 1024
    i32.add
    local.get $slot
    i32.const 640
    i32.mul
    i32.add
    local.set $ctrl
    ;; Handle native left-click / tap event from previous frame
    local.get $can_toggle
    if $check_btn_click
      local.get $ctrl
      i32.load offset=448
      local.get $frame_id
      i32.eq
      if $btn_cur_frame
        local.get $ctrl
        i32.load8_u offset=440
        local.get $ctrl
        i32.load offset=512
        i32.or
        if $btn_clicked
          local.get $bridge
          local.get $slot
          i32.store offset=16
          local.get $bridge
          local.get $role
          i32.const 4
          i32.eq
          i32.store8 offset=20
          local.get $bridge
          local.get $bridge
          i32.load offset=12
          i32.const 1
          i32.add
          i32.store offset=12
        end
      end
    end
    ;; Select StyledText & measure exact 12px text width (trunc(12*0.12*2)<<1 = 4.0)
    local.get $bridge
    i32.const 832
    i32.add
    local.get $bridge
    i32.const 896
    i32.add
    local.get $can_toggle
    select
    local.tee $st
    call $f0389_measureTextWidthCached
    f32.const 4.0
    f32.add
    local.tee $text_w
    f32.const 14.0
    f32.add
    f32.const 56.0
    f32.max
    local.set $btn_w
    local.get $col_w
    local.get $btn_w
    f32.sub
    f32.const 0.5
    f32.mul
    local.set $btn_x
    local.get $col_h
    f32.const 20.0
    f32.sub
    f32.const 0.5
    f32.mul
    local.set $btn_y
    global.get $g0
    i32.const 16
    i32.sub
    local.tee $frame
    global.set $g0
    ;; RGB: gold #e3b536 (3585507), teal #5d979c (10262365), gray #777777 (7829367)
    local.get $role
    i32.const 3
    i32.eq
    if $rgb_gold
      local.get $frame
      i32.const 3585507
      i32.store offset=0
    else
      local.get $can_toggle
      if $rgb_teal
        local.get $frame
        i32.const 10262365
        i32.store offset=0
      else
        local.get $frame
        i32.const 7829367
        i32.store offset=0
      end
    end
    ;; Draw native rounded button (same border=4, radius=4, height=20 as native Kick)
    local.get $ctx
    local.get $ctrl
    i32.const 0
    local.get $can_toggle
    select
    local.get $frame
    f32.const 4.0
    f32.const 4.0
    local.get $btn_x
    local.get $btn_y
    local.get $btn_w
    f32.const 20.0
    local.get $can_toggle
    i32.const 0
    call $f0470_drawRoundedControl
    ;; Record screen-space bounds in bridge + 129024 + slot * 20
    local.get $ctx
    f32.load offset=0
    local.set $m_a
    local.get $ctx
    f32.load offset=12
    local.set $m_d
    local.get $ctx
    f32.load offset=16
    local.set $m_e
    local.get $ctx
    f32.load offset=20
    local.set $m_f
    local.get $bridge
    i32.const 129024
    i32.add
    local.get $slot
    i32.const 20
    i32.mul
    i32.add
    local.tee $bptr
    local.get $m_e
    local.get $btn_x
    local.get $m_a
    f32.mul
    f32.add
    f32.store offset=0
    local.get $bptr
    local.get $m_f
    local.get $btn_y
    local.get $m_d
    f32.mul
    f32.add
    f32.store offset=4
    local.get $bptr
    local.get $m_e
    local.get $btn_x
    local.get $btn_w
    f32.add
    local.get $m_a
    f32.mul
    f32.add
    f32.store offset=8
    local.get $bptr
    local.get $m_f
    local.get $btn_y
    f32.const 20.0
    f32.add
    local.get $m_d
    f32.mul
    f32.add
    f32.store offset=12
    local.get $bptr
    local.get $frame_id
    i32.store offset=16
    ;; Center 12px Officer label inside button
    local.get $ctx
    local.get $saved0
    i64.store offset=0
    local.get $ctx
    local.get $saved8
    i64.store offset=8
    local.get $ctx
    local.get $saved16
    i64.store offset=16
    local.get $ctx
    local.get $btn_x
    local.get $btn_w
    local.get $text_w
    f32.sub
    f32.const 0.5
    f32.mul
    f32.add
    local.get $btn_y
    f32.const 1.6
    f32.add
    call $f_world_ui_translate_ctx
    local.get $st
    local.get $ctx
    call $f0401_drawStyledText
    ;; Restore transform & stack frame
    local.get $ctx
    local.get $saved0
    i64.store offset=0
    local.get $ctx
    local.get $saved8
    i64.store offset=8
    local.get $ctx
    local.get $saved16
    i64.store offset=16
    local.get $ctx
    i32.const 1
    i32.store8 offset=48
    local.get $frame
    i32.const 16
    i32.add
    global.set $g0)
