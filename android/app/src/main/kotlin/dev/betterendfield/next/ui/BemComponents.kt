package dev.betterendfield.next.ui

import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.CutCornerShape
import androidx.compose.foundation.text.BasicText
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.RectangleShape
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.semantics.ProgressBarRangeInfo
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.disabled
import androidx.compose.ui.semantics.progressBarRangeInfo
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.setProgress
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.TextUnit
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import dev.betterendfield.next.UiSkin

/** Header shared by the Java pages, the standalone activities and the WebView toolbar. */
@Composable
internal fun PageHeader(
    title: String,
    back: String = "",
    onBack: Runnable? = null,
    trailing: String = "",
    onTrailing: Runnable? = null,
    panel: Boolean = false,
) {
    val p = LocalBemPalette.current
    val band = p.isBa && !panel
    val ink = if (band) Color.White else p.text
    val plate = if (band) BaPlate else RectangleShape
    val config = LocalConfiguration.current
    val compact = trailing.isNotEmpty() && config.screenWidthDp < 372 * config.fontScale
    Row(
        Modifier.fillMaxWidth()
            .then(if (panel) Modifier else Modifier.padding(horizontal = 12.dp, vertical = 9.dp))
            .clip(plate)
            .background(if (band) BaNavy else p.paper)
            .drawBehind {
                if (band) {
                    drawLine(p.signal, Offset(size.height * .18f, 0f),
                        Offset(0f, size.height), 10.dp.toPx())
                    facets(p.signal.copy(alpha = .17f))
                    drawRect(BaGold, Offset(20.dp.toPx(), size.height - 3.dp.toPx()),
                        Size(36.dp.toPx(), 3.dp.toPx()))
                } else if (p.isBa) {
                    facets(p.signal.copy(alpha = .16f))
                    drawRect(BaGold, Offset(center.x - 28.dp.toPx(), size.height - 3.dp.toPx()),
                        Size(56.dp.toPx(), 3.dp.toPx()))
                } else if (p.isEndfield) {
                    drawRect(p.signal, size = Size(5.dp.toPx(), size.height))
                } else if (p.isRhine) {
                    drawRect(TechnicalInk, size = Size(5.dp.toPx(), size.height))
                }
            }
            .then(if (onBack != null && back.isNotEmpty()) Modifier.clickable { onBack.run() } else Modifier)
            .heightIn(min = 48.dp)
            .padding(horizontal = if (band) 19.dp else 14.dp, vertical = 7.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        if (back.isNotEmpty()) {
            Txt(back, ink, 24, modifier = Modifier.padding(end = 10.dp))
        }
        val centered = panel && p.isBa
        if (centered) Spacer(Modifier.width(40.dp))
        Txt(title, ink, if (panel || compact) 18 else 21, weight = FontWeight.Bold,
            maxLines = 2, modifier = Modifier.weight(1f),
            align = if (centered) TextAlign.Center else TextAlign.Start)
        if (trailing.isNotEmpty()) {
            if (centered) {
                Box(
                    Modifier.size(40.dp).clickable(role = Role.Button) { onTrailing?.run() }
                        .semantics { contentDescription = trailing },
                    contentAlignment = Alignment.Center,
                ) {
                    Txt("×", p.text, 25)
                }
            } else {
                // Two lines for the preview link on narrow devices keep room for the page name.
                val linkWidth = if (compact) 88.dp * config.fontScale else 154.dp * config.fontScale
                Txt(trailing, ink, 14, maxLines = 2, align = TextAlign.Center, modifier = Modifier
                    .widthIn(max = linkWidth).clickable(role = Role.Button) { onTrailing?.run() }
                    .padding(horizontal = 5.dp, vertical = 8.dp))
            }
        } else if (p.technical) {
            Canvas(Modifier.padding(start = 8.dp).size(40.dp, 10.dp)) {
                if (p.isEndfield) hatch(TechnicalInk)
                else {
                    drawLine(TechnicalInk, Offset(0f, center.y), Offset(size.width - 9.dp.toPx(), center.y))
                    drawRect(RhineOrange, Offset(size.width - 7.dp.toPx(), center.y - 3.5.dp.toPx()),
                        Size(7.dp.toPx(), 7.dp.toPx()))
                }
            }
        }
    }
}

@Composable
internal fun Txt(
    text: String,
    color: Color,
    size: Int = 14,
    mono: Boolean = false,
    weight: FontWeight = FontWeight.Normal,
    spacing: TextUnit = TextUnit.Unspecified,
    maxLines: Int = Int.MAX_VALUE,
    modifier: Modifier = Modifier,
    align: TextAlign = TextAlign.Start,
    display: Boolean = false,
) {
    val p = LocalBemPalette.current
    BasicText(
        text = text,
        modifier = modifier,
        maxLines = maxLines,
        overflow = if (maxLines < Int.MAX_VALUE) TextOverflow.Ellipsis else TextOverflow.Clip,
        style = TextStyle(
            color = color,
            fontSize = size.sp,
            fontFamily = when {
                display -> p.display
                mono -> FontFamily.Monospace
                else -> FontFamily.SansSerif
            },
            fontWeight = weight,
            letterSpacing = spacing,
            textAlign = align,
        ),
    )
}

@Composable
internal fun BemDivider(modifier: Modifier = Modifier) {
    Box(modifier.fillMaxWidth().height(1.dp).background(LocalBemPalette.current.borderSoft))
}

@Composable
internal fun GroupLabel(text: String, modifier: Modifier = Modifier) {
    val p = LocalBemPalette.current
    Row(
        modifier.fillMaxWidth().padding(top = 9.dp, bottom = 6.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        if (!p.isRhine) {
            Box(Modifier.width(if (p.isEndfield) 8.dp else 3.dp).height(14.dp).background(p.signal))
            Spacer(Modifier.width(7.dp))
        }
        val ink = when (p.skin) {
            UiSkin.DEFAULT -> p.text2
            UiSkin.RHINE -> Color.White
            else -> p.accent
        }
        Txt(text, ink, 13, weight = FontWeight.Bold,
            modifier = if (p.isRhine) Modifier.background(TechnicalInk)
                .padding(horizontal = 6.dp, vertical = 2.dp) else Modifier)
        Spacer(Modifier.width(10.dp))
        Box(Modifier.weight(1f).height(1.dp).background(p.border))
    }
}

@Composable
internal fun SettingRow(
    modifier: Modifier = Modifier,
    content: @Composable RowScope.() -> Unit,
) {
    Row(
        modifier.fillMaxWidth().heightIn(min = 50.dp),
        verticalAlignment = Alignment.CenterVertically,
        content = content,
    )
}

@Composable
internal fun Tag(text: String, on: Boolean, modifier: Modifier = Modifier) {
    val p = LocalBemPalette.current
    val shape = if (p.skin == UiSkin.DEFAULT) CutCornerShape(topEnd = 6.dp) else p.controlShape
    Box(
        modifier.clip(shape)
            .background(if (on) p.signal else p.field)
            .then(if (on) Modifier else Modifier.border(1.dp, p.border, shape))
            .padding(horizontal = 8.dp, vertical = 3.dp),
    ) {
        Txt(text, if (on) p.signalInk else p.text2, 11, weight = FontWeight.SemiBold)
    }
}

@Composable
internal fun SquareSwitch(
    checked: Boolean,
    onToggle: () -> Unit,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    label: String = "",
) {
    val p = LocalBemPalette.current
    val original = p.skin == UiSkin.DEFAULT
    val width = if (p.isBa) 50.dp else if (original) 38.dp else 44.dp
    val height = if (p.isBa) 24.dp else if (original) 20.dp else 22.dp
    val thumb = height - 6.dp
    val trackShape = when {
        p.isBa -> CircleShape
        p.isEndfield -> CutCornerShape(bottomEnd = 4.dp)
        else -> RectangleShape
    }
    val offTrack = when {
        p.isBa -> Color(0xFF829BB5)
        p.technical -> Color(0xFF868780)
        else -> p.track
    }
    val progress by animateFloatAsState(if (checked) 1f else 0f, tween(140), label = "switch")
    Box(
        modifier.size(50.dp, 46.dp)
            .semantics { if (label.isNotBlank()) contentDescription = label }
            .toggleable(checked, enabled = enabled, role = Role.Switch) { onToggle() },
        contentAlignment = Alignment.Center,
    ) {
        Box(Modifier.size(width, height).clip(trackShape).background(if (checked) p.signal else offTrack)) {
            if (!original) {
                Canvas(
                    Modifier.align(if (checked) Alignment.CenterStart else Alignment.CenterEnd)
                        .padding(horizontal = 6.dp).size(11.dp),
                ) {
                    val stroke = 1.8.dp.toPx()
                    if (checked) {
                        val joint = Offset(size.width * .36f, size.height * .8f)
                        drawLine(p.text, Offset(0f, center.y), joint, stroke, StrokeCap.Round)
                        drawLine(p.text, joint, Offset(size.width, size.height * .17f), stroke, StrokeCap.Round)
                    } else drawLine(Color.White, Offset(0f, center.y), Offset(size.width, center.y), stroke)
                }
            }
            Box(
                Modifier.align(Alignment.CenterStart).offset(x = 3.dp + (width - height) * progress)
                    .size(thumb).background(
                        if (checked && !p.isBa) p.signalInk else p.thumbOff,
                        if (p.isBa || p.isRhine) CircleShape else RectangleShape,
                    ),
            )
        }
    }
}

/** Draw and hit-test against the same interval between the thumb's two end positions. */
@Composable
internal fun ThinSlider(
    value: Float,
    onChange: (Float) -> Unit,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    label: String = "",
    onFinished: (() -> Unit)? = null,
) {
    val finish by rememberUpdatedState(onFinished)
    val p = LocalBemPalette.current
    val v = value.coerceIn(0f, 1f)
    val changeValue by rememberUpdatedState(onChange)
    val radius = if (p.skin == UiSkin.DEFAULT) 4.dp else 8.dp
    fun fraction(x: Float, width: Int, inset: Float) =
        ((x - inset) / (width - 2 * inset).coerceAtLeast(1f)).coerceIn(0f, 1f)

    Canvas(
        modifier.height(38.dp)
            .semantics {
                if (label.isNotEmpty()) contentDescription = label
                progressBarRangeInfo = ProgressBarRangeInfo(v, 0f..1f)
                if (!enabled) disabled()
                else setProgress {
                    changeValue(it.coerceIn(0f, 1f))
                    finish?.invoke()
                    true
                }
            }
            .pointerInput(enabled, radius) {
                if (enabled) detectTapGestures {
                    changeValue(fraction(it.x, size.width, radius.toPx()))
                    finish?.invoke()
                }
            }
            .pointerInput(enabled, radius) {
                if (enabled) detectHorizontalDragGestures(
                    onDragEnd = { finish?.invoke() }, onDragCancel = { finish?.invoke() },
                ) { change, _ ->
                    changeValue(fraction(change.position.x, size.width, radius.toPx()))
                }
            },
    ) {
        val r = radius.toPx()
        val start = Offset(r, center.y)
        val end = Offset(size.width - r, center.y)
        val point = Offset(r + (size.width - 2 * r) * v, center.y)
        drawLine(p.track, start, end, (if (p.isBa) 5.dp else 2.dp).toPx(), StrokeCap.Round)
        when {
            p.isBa -> {
                val blue = Brush.verticalGradient(
                    listOf(p.signal, Color(0xFF20B3EB), Color(0xFF188ACA)),
                    center.y - 3.dp.toPx(), center.y + 3.dp.toPx(),
                )
                drawLine(blue, start, point, 6.dp.toPx(), StrokeCap.Round)
                drawCircle(BaNavy.copy(alpha = .28f), r + 1.dp.toPx(), point + Offset(0f, 1.dp.toPx()))
                drawCircle(Color.White, r, point)
                drawCircle(blue, r - 2.dp.toPx(), point)
            }
            p.technical -> {
                drawLine(TechnicalInk, start, point, 4.dp.toPx())
                drawCircle(p.signal, r, point)
                drawCircle(TechnicalInk, r - 3.dp.toPx(), point)
            }
            else -> {
                drawLine(p.accent, start, point, 2.dp.toPx())
                drawRect(p.accent, Offset(point.x - r, point.y - 2 * r), Size(2 * r, 4 * r))
            }
        }
    }
}

@Composable
internal fun ActionButton(
    text: String,
    primary: Boolean,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    onClick: () -> Unit = {},
) {
    val p = LocalBemPalette.current
    val shape = if (p.skin == UiSkin.DEFAULT && primary) CutCornerShape(topEnd = 10.dp) else p.actionShape
    val face = when {
        p.isBa -> if (primary) p.signal else Color(0xFFEAF4FF)
        p.technical -> if (primary) TechnicalInk else p.borderSoft
        primary -> p.accent
        else -> Color.Transparent
    }
    val ink = when {
        p.isBa -> p.text
        primary -> p.accentInk
        else -> p.text
    }
    Box(
        modifier.heightIn(min = 44.dp).alpha(if (enabled) 1f else .5f)
            .clip(shape).background(face)
            .then(if (primary && !p.isBa) Modifier else Modifier.border(1.dp, p.border, shape))
            .drawBehind {
                if (p.isBa) {
                    facets(Color.White.copy(alpha = .22f))
                    drawRect(BaNavy.copy(alpha = .16f), Offset(0f, size.height - 3.dp.toPx()),
                        Size(size.width, 3.dp.toPx()))
                }
                if (p.technical && primary) {
                    drawRect(p.signal, Offset(0f, size.height - 4.dp.toPx()), Size(15.dp.toPx(), 4.dp.toPx()))
                }
            }
            .clickable(enabled = enabled, role = Role.Button, onClick = onClick)
            .padding(horizontal = if (p.isBa) 12.dp else 7.dp, vertical = 6.dp),
        contentAlignment = Alignment.Center,
    ) {
        Txt(text, ink, 14, weight = FontWeight.SemiBold, maxLines = 2, align = TextAlign.Center)
    }
}
