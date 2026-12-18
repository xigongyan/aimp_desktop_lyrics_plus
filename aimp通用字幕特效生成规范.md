# AIMP Desktop Lyrics Plus 通用字幕特效生成规范

适用于支持 JSON 样式包和 Lua 绘制的插件版本。按本文即可生成可导入的效果与字幕样式。PNG 图片仍在开发清单中。

## 1. 文件格式与导入

| 用途 | 文件 | 导入位置 |
|---|---|---|
| 分享完整样式和依赖效果 | .aimplbundle，UTF-8 JSON | 歌曲样式 → 导入 |
| 分享字体、配色和效果引用 | .aimplstyle，UTF-8 JSON | 歌曲样式 → 导入 |
| 只新增换句或染色效果 | .aimpleffects，UTF-8 文本 | 对应效果行的导入按钮，或歌曲样式 → 导入 |

缺字体会提示，样式仍可导入。缺自定义效果会阻止导入。分享时优先交付带依赖的一体包。

## 2. JSON 字段

根对象包含 format、version、style；一体包还须包含 effects，只有内置效果时填空数组。format 分别使用 AIMP-LYRIC-BUNDLE 和 AIMP-LYRIC-STYLE，version 为整数 1。独立样式省略 effects。对象键可任意排序，文件最大 256 KiB。

- font 是字体家族，font_face 为字面名称或空字符串。font_weight 是 1 到 999 的整数，常规为 400。font_style 是 0（常规）、1（倾斜）或 2（斜体）。
- font_size_current 和 font_size_normal 均为 8 到 100，line_spacing 为 0.5 到 4，自定义色板 color_scheme 填整数 6。渐变中点为 1 到 99 的整数。
- colors 包含示例中的全部 11 个键。颜色使用 RGBA 数组，四个分量均为 0 到 1。base 对应未唱，played 对应已唱，custom 四项可复用对应颜色。
- base_glow 和 played_glow 都包含 radius 和 color。radius 为 0 到 24 的整数，color 为 RGBA 或 null。启用字段使用 true 或 false。
- display_effect 和 reveal_effect 必须引用对应类别的 ID。ID 最多 80 字符，仅用 ASCII 字母、数字、点、下划线和连字符。样式和效果名称最多 120 字符。自定义效果的 translation_key 用 "-"。更新动画时用新 ID，同类别同 ID 会保留已有定义。

### 换句效果 display

| 字段 | 取值 |
|---|---|
| duration_ms | 整数 0 到 4000。使用 Lua 或粒子时须大于 0 |
| layout 和 easing | single 或 relay；linear 或 smooth |
| out_x、out_y、in_x、in_y | -300 到 300 |
| out_scale、in_scale | 0.25 到 2 |
| out_bloom、in_bloom | 0 到 32 |
| slot、preview_scale、preview_opacity | 分别为 0.1 到 0.5、0.25 到 1、0 到 1，用于接力布局 |

### 单字染色 reveal

| 字段 | 取值 |
|---|---|
| mask | clip 裁切、linear 线性、radial 径向、fade 整字混色、step 整字跳变 |
| dx、dy | -1 到 1，不能同时为 0 |
| feather | 0.005 到 0.5 |
| accent | 0 到 1。非零仅用于方向 1、0 的 linear |
| radius、solid | 0.5 到 2 与 0.05 到 0.95，用于径向扩散 |

progress_script 为最多 64 条指令的后缀表达式。t 是进度，支持数字、+、-、*、min、max、> 和 sin。结果限制在 0 到 1。单字 clip 和 step 不支持该字段。带进度脚本的 fade 和 radial 可选 preview 对象，包含 distance（1 到 8 个字宽）和 script，此时 t 为前沿接近程度。radial 的预亮脚本返回径向亮区的扩张进度。

lua_draw 是单行 Lua 绘制代码，与 particles 二选一。particles 包含 count、lifetime_ms、radius、velocity_x、velocity_y、hot_color、ash_color、centered、scripts。数量 1 到 64，寿命 40 到 4000 毫秒，半径 0.5 到 8，速度范围 -400 到 400，速度占位可填 0。颜色为六位十六进制字符串。centered 为布尔值。scripts 需含 x、y、scale、opacity、color 五段后缀表达式，额外输入 i（归一化粒子序号）和 r（稳定随机值）。

## 3. Lua 绘制接口

坐标原点为退场歌词行或正在染色的字形中心，向右、向下为正，单位为 96 DPI 像素。t 是进度，width 和 height 是绘制范围，seed 是稳定种子。支持局部变量、循环、函数和宿主提供的 sin、cos。

逐字效果可读取布尔值 `style_reversed`。对应歌词句启用「反转歌词样式」且逐字高亮可用时，该值为真。作者可以根据它决定粒子的运动、角度和颜色。脚本的进度仍从 0 到 1，原有的染色遮罩和粒子绘制规则照常执行。

| 函数 | 参数 |
|---|---|
| ellipse | RGB、透明度、x、y、横半径、纵半径 |
| ring | RGB、透明度、x、y、横半径、纵半径、线宽 |
| line | RGB、透明度、起点 x、起点 y、终点 x、终点 y、线宽 |
| polygon | RGB、透明度、连续 3 到 12 个顶点的 x、y |

RGB 用 0xRRGGBB，透明度 0 到 1，坐标 -2048 到 2048，半径 0 到 2048，线宽 0.1 到 64。单段代码最多 16384 字符，每次最多提交 256 条绘制指令，受 512 KiB 内存和 20000 条指令限制。每帧最多调用 12 段绘制脚本。导入时会运行一个模拟帧，播放中某次脚本失败时只丢弃该次绘制。

## 4. 可直接导入的 JSON 示例

保存为 ice-crystal.aimplbundle，在「歌曲样式 → 导入」打开。

```json
{
  "format": "AIMP-LYRIC-BUNDLE",
  "version": 1,
  "style": {
    "name": "示例 · 冰晶",
    "font": "Microsoft YaHei",
    "font_face": "",
    "font_weight": 400,
    "font_style": 0,
    "display_effect": "example.ice.transition-v1",
    "reveal_effect": "example.ice.glyph-v1",
    "highlight_enabled": true,
    "glow_enabled": true,
    "background_enabled": false,
    "unplayed_gradient_midpoint": 54,
    "played_gradient_midpoint": 62,
    "font_size_current": 43.2,
    "font_size_normal": 36,
    "line_spacing": 1.6,
    "color_scheme": 6,
    "colors": {
      "base_top": [0.66, 0.73, 0.79, 1],
      "base_bottom": [0.38, 0.46, 0.56, 1],
      "base_outline": [0.15, 0.22, 0.3, 0.75],
      "played_top": [0.98, 0.99, 1, 1],
      "played_bottom": [0.66, 0.84, 0.96, 1],
      "played_outline": [0.21, 0.36, 0.47, 0.75],
      "background": [0, 0, 0, 0.45],
      "custom_base_top": [0.66, 0.73, 0.79, 1],
      "custom_base_bottom": [0.38, 0.46, 0.56, 1],
      "custom_played_top": [0.98, 0.99, 1, 1],
      "custom_played_bottom": [0.66, 0.84, 0.96, 1]
    },
    "base_glow": {
      "radius": 1,
      "color": null
    },
    "played_glow": {
      "radius": 2,
      "color": [0.71, 0.9, 1, 1]
    }
  },
  "effects": [
    {
      "kind": "display",
      "id": "example.ice.transition-v1",
      "name": "冰晶飘落",
      "translation_key": "-",
      "duration_ms": 460,
      "layout": "single",
      "easing": "smooth",
      "out_x": -3,
      "out_y": 7,
      "out_scale": 0.995,
      "in_x": 2,
      "in_y": -6,
      "in_scale": 1.005,
      "out_bloom": 0,
      "in_bloom": 0,
      "slot": 0.46,
      "preview_scale": 0.86,
      "preview_opacity": 0.65,
      "lua_draw": "local a=sin(t*3.14159)*0.55; for i=1,6 do local x=(i-3.5)*width*0.12; local y=-14+t*28+(i%3)*4; polygon(0xE6F6FF,a,x-2,y,x-1,y-1.7,x+1,y-1.7,x+2,y,x+1,y+1.7,x-1,y+1.7) end"
    },
    {
      "kind": "reveal",
      "id": "example.ice.glyph-v1",
      "name": "字尖雪光",
      "translation_key": "-",
      "mask": "fade",
      "dx": 1,
      "dy": 0,
      "feather": 0.1,
      "accent": 0,
      "radius": 0.975,
      "solid": 0.74,
      "progress_script": "t t * 3 t 2 * - *",
      "lua_draw": "local a=sin(t*3.14159)*0.6; local x=width*(t-0.5); local y=-height*0.45; line(0xEAF8FF,a,x-2,y,x+2,y,0.6); line(0xEAF8FF,a,x,y-2,x,y+2,0.6)"
    }
  ]
}
```

## 5. 独立 .aimpleffects 示例

首行为 AIMP-LYRIC-EFFECTS-1。每条效果一行，名称和脚本加双引号。可用空行和 # 开头的注释。最大 128 KiB，最多 256 个效果。可选块依次为 script1、单字预亮 ahead1，最后选 draw1 或 particles1。旧文本样式包仍可导入，新导出使用 JSON。

```text
AIMP-LYRIC-EFFECTS-1
display example.ice.transition-v1 "冰晶飘落" - 460 single smooth -3 7 0.995 2 -6 1.005 0 0 0.46 0.86 0.65 draw1 "local a=sin(t*3.14159)*0.55; polygon(0xE6F6FF,a,-2,0,-1,-1.7,1,-1.7,2,0,1,1.7,-1,1.7)"
reveal example.ice.glyph-v1 "字尖雪光" - fade 1 0 0.10 0 0.975 0.74 script1 "t t * 3 t 2 * - *" draw1 "ellipse(0xEAF8FF,sin(t*3.14159)*0.6,0,-height*0.4,1.2,1.2)"
```

## 6. 生成和交付检查

1. 确定主题、未唱配色、已唱配色、换句动作与单字装饰。
2. 复制完整 JSON 示例，为新效果分配 ID，并同步修改 style 的引用。
3. 检查布尔值、整数发光半径和缺省颜色 null。用 JSON 序列化器转义 Lua 内的引号和反斜杠。
4. 导入并试听短句、长句、暂停与跳播。只交付 .aimplstyle 时，另外确认接收方已安装所需效果。
