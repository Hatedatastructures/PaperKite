import 'package:material_ui/material_ui.dart';

import '../../widgets/winui3/winui3_controls.dart';

/// 虚拟 Xbox 手柄（ViGEmBus）状态、死区滑块与测试入口卡片（V2.2）。
class GamepadDiagnosticsCard extends StatefulWidget {
  const GamepadDiagnosticsCard({
    super.key,
    required this.DriverPresent,
    required this.ConnectedMask,
    this.InitialDeadzonePercent = 0.0,
    this.OnDeadzoneChanged,
    this.OnInstallDriver,
    this.OnTestRumble,
  });

  final bool DriverPresent;
  final int ConnectedMask;
  final double InitialDeadzonePercent;
  final ValueChanged<double>? OnDeadzoneChanged;
  final VoidCallback? OnInstallDriver;
  final VoidCallback? OnTestRumble;

  @override
  State<GamepadDiagnosticsCard> createState() => _GamepadDiagnosticsCardState();
}

class _GamepadDiagnosticsCardState extends State<GamepadDiagnosticsCard> {
  late double _DeadzonePercent = widget.InitialDeadzonePercent.clamp(0.0, 25.0);

  @override
  void didUpdateWidget(GamepadDiagnosticsCard Old) {
    super.didUpdateWidget(Old);
    if ((Old.InitialDeadzonePercent - widget.InitialDeadzonePercent).abs() > 0.05) {
      _DeadzonePercent = widget.InitialDeadzonePercent.clamp(0.0, 25.0);
    }
  }

  @override
  Widget build(BuildContext Context) {
    final T = FluentTokens.FromContext(Context);
    final Slots = [
      for (var I = 0; I < 4; I++) (widget.ConnectedMask & (1 << I)) != 0,
    ];
    return WinUiSurface(
      Radius: 8,
      Child: Padding(
        padding: const EdgeInsets.all(14),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Row(
              children: [
                const FluentLineIcon(WorkspaceSymbols.SlidersHorizontal, SizeValue: 18),
                const SizedBox(width: 8),
                Expanded(
                  child: Text(
                    '虚拟 Xbox 手柄 (ViGEmBus)',
                    style: TextStyle(
                      fontSize: 14,
                      fontWeight: FontWeight.w600,
                      color: T.Ink,
                    ),
                  ),
                ),
                Container(
                  width: 8,
                  height: 8,
                  decoration: BoxDecoration(
                    shape: BoxShape.circle,
                    color: widget.DriverPresent ? T.Success : T.InkTertiary,
                  ),
                ),
                const SizedBox(width: 6),
                Text(
                  widget.DriverPresent ? '已就绪' : '未安装',
                  style: TextStyle(fontSize: 12, color: T.InkSecondary),
                ),
              ],
            ),
            const SizedBox(height: 10),
            Wrap(
              spacing: 8,
              children: [
                for (var I = 0; I < 4; I++)
                  Chip(
                    visualDensity: VisualDensity.compact,
                    label: Text(
                      '槽位 ${I + 1} · ${Slots[I] ? '已连接' : '空闲'}',
                      style: const TextStyle(fontSize: 11),
                    ),
                  ),
              ],
            ),
            const SizedBox(height: 10),
            Row(
              children: [
                Text(
                  '摇杆死区：${_DeadzonePercent.toStringAsFixed(1)}%',
                  style: TextStyle(fontSize: 12, color: T.InkSecondary),
                ),
                Expanded(
                  child: Slider(
                    value: _DeadzonePercent,
                    min: 0,
                    max: 25,
                    divisions: 50,
                    onChanged: (V) => setState(() => _DeadzonePercent = V),
                    onChangeEnd: widget.OnDeadzoneChanged,
                  ),
                ),
                if (!widget.DriverPresent && widget.OnInstallDriver != null)
                  WinUiButton(
                    Label: '安装驱动',
                    Compact: true,
                    OnPressed: widget.OnInstallDriver,
                  )
                else if (widget.OnTestRumble != null)
                  WinUiButton(
                    Label: '震动测试',
                    Compact: true,
                    OnPressed: widget.DriverPresent ? widget.OnTestRumble : null,
                  ),
              ],
            ),
          ],
        ),
      ),
    );
  }
}
