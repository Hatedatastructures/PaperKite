import 'package:material_ui/material_ui.dart';

/// 单个内容区的切换。只绘制新内容，不保留旧设备画面和点击区域。
class PaneTransition extends StatefulWidget {
  const PaneTransition({
    super.key,
    required this.Selection,
    required this.Child,
    this.Travel = const Offset(0, 12),
    this.DurationMs = 210,
  });

  final Object? Selection;
  final Widget Child;
  final Offset Travel;
  final int DurationMs;

  @override
  State<PaneTransition> createState() => _PaneTransitionState();
}

class _PaneTransitionState extends State<PaneTransition>
    with SingleTickerProviderStateMixin {
  late final AnimationController _Progress = AnimationController(
    vsync: this,
    value: 1,
  );
  bool _Enabled = true;

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    _Enabled =
        !MediaQuery.disableAnimationsOf(context) &&
        TickerMode.valuesOf(context).enabled;
    if (!_Enabled && !_Progress.isCompleted) _Progress.value = 1;
  }

  @override
  void didUpdateWidget(PaneTransition Old) {
    super.didUpdateWidget(Old);
    if (!_Enabled || widget.Selection == Old.Selection) return;
    _Progress.duration = Duration(milliseconds: widget.DurationMs);
    _Progress.forward(from: 0);
  }

  @override
  void dispose() {
    _Progress.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext Context) => AnimatedBuilder(
    animation: _Progress,
    child: RepaintBoundary(child: widget.Child),
    builder: (_, Content) {
      final Remaining = 1 - Curves.easeOutCubic.transform(_Progress.value);
      return Transform.translate(
        offset: widget.Travel * Remaining,
        child: Content,
      );
    },
  );
}
