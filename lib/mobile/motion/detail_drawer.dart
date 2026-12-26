import 'package:material_ui/material_ui.dart';

import '../core/native_bridges.dart';
import '../theme/coloros_style.dart';

/// 平板详情抽屉。位移和遮罩共用一个进度，手指拖动只更新本地合成层。
class TabletDetailDrawer extends StatefulWidget {
  const TabletDetailDrawer({
    super.key,
    required this.Width,
    required this.Content,
    required this.OnClose,
  });

  final double Width;
  final Widget? Content;
  final VoidCallback OnClose;

  @override
  State<TabletDetailDrawer> createState() => _TabletDetailDrawerState();
}

class _TabletDetailDrawerState extends State<TabletDetailDrawer>
    with SingleTickerProviderStateMixin {
  late final AnimationController _Position;
  Widget? _Leaving;
  bool _Reduced = false;
  bool _Dragging = false;

  @override
  void initState() {
    super.initState();
    _Position = AnimationController(
      vsync: this,
      value: widget.Content == null ? 0 : 1,
    );
  }

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    _Reduced = MediaQuery.disableAnimationsOf(context);
    if (_Reduced && !_Dragging) {
      _Position.value = widget.Content == null ? 0 : 1;
      _Leaving = null;
    }
  }

  @override
  void didUpdateWidget(TabletDetailDrawer Old) {
    super.didUpdateWidget(Old);
    if ((widget.Content == null) == (Old.Content == null)) return;
    _Dragging = false;
    _Leaving = widget.Content == null ? Old.Content : null;
    _Settle();
  }

  void _Settle() {
    final Open = widget.Content != null;
    final Target = Open ? 1.0 : 0.0;
    if (_Reduced || _Position.value == Target) {
      _Position.value = Target;
      _Leaving = null;
      return;
    }
    final Distance = (Target - _Position.value).abs();
    final DurationMs = (Distance * (Open ? 260 : 210)).round().clamp(90, 260);
    _Position.animateTo(
      Target,
      duration: Duration(milliseconds: DurationMs),
      curve: Curves.easeOutCubic,
    ).then((_) {
      if (mounted && widget.Content == null && _Leaving != null)
        setState(() => _Leaving = null);
    });
  }

  @override
  void dispose() {
    _Position.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext Context) {
    final Content = widget.Content ?? _Leaving;
    if (Content == null) return const SizedBox.shrink();
    final Insets = MediaQuery.paddingOf(Context);
    final Mask = ColorOsPalette.Mask(
      Theme.of(Context).brightness == Brightness.dark,
    );
    final Travel = widget.Width + Insets.right + 32;
    final Closing = widget.Content == null;
    return ExcludeSemantics(
      excluding: Closing,
      child: AbsorbPointer(
        absorbing: Closing,
        child: AnimatedBuilder(
          animation: _Position,
          child: Align(
            alignment: Alignment.centerRight,
            child: GestureDetector(
              onHorizontalDragStart: (_) {
                _Position.stop();
                _Dragging = true;
              },
              onHorizontalDragUpdate: (Details) {
                if (_Dragging) _Position.value -= Details.delta.dx / Travel;
              },
              onHorizontalDragEnd: (Details) {
                if (!_Dragging) return;
                _Dragging = false;
                final Velocity = Details.velocity.pixelsPerSecond.dx;
                if (Velocity > 420 ||
                    (Velocity >= -420 && _Position.value < .72)) {
                  HapticCue.Detent();
                  widget.OnClose();
                } else {
                  _Settle();
                }
              },
              onHorizontalDragCancel: () {
                if (!_Dragging) return;
                _Dragging = false;
                _Settle();
              },
              child: Padding(
                padding: EdgeInsets.fromLTRB(
                  14,
                  Insets.top + 14,
                  Insets.right + 14,
                  Insets.bottom + 14,
                ),
                child: RepaintBoundary(
                  child: LuminousSurface(
                    MaterialKind: LuminousMaterial.Panel,
                    Width: widget.Width,
                    RadiusValue: 32,
                    Weight: 3,
                    EnableBlur: false,
                    Child: Material(color: Colors.transparent, child: Content),
                  ),
                ),
              ),
            ),
          ),
          builder: (_, Panel) => Stack(
            fit: StackFit.expand,
            children: [
              GestureDetector(
                behavior: HitTestBehavior.opaque,
                onTap: widget.OnClose,
                child: ColoredBox(
                  color: Mask.withValues(alpha: Mask.a * _Position.value),
                ),
              ),
              Transform.translate(
                offset: Offset(Travel * (1 - _Position.value), 0),
                child: Panel,
              ),
            ],
          ),
        ),
      ),
    );
  }
}
