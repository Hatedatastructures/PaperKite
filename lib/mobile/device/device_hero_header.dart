part of 'device_detail_page.dart';

/// ColorOS 17 `Enco Free4` 风格设备实时预览舞台：`R=22dp` 超椭圆 + 柔影 + 左上流体云状态胶囊。
class _DeviceHeroHeader extends StatelessWidget {
  const _DeviceHeroHeader({
    required this.Online,
    required this.Thumbnail,
    required this.OnTapPreview,
  });

  final bool Online;
  final Uint8List? Thumbnail;
  final VoidCallback? OnTapPreview;

  @override
  Widget build(BuildContext Context) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    const StageShape = ColorOsSquircleShape(RadiusValue: 22, Weight: 2.5);
    return Container(
      decoration: BoxDecoration(
        borderRadius: BorderRadius.circular(22),
        boxShadow: Dark
            ? const [
                BoxShadow(
                  color: Color(0x66000000),
                  blurRadius: 24,
                  spreadRadius: -4,
                  offset: Offset(0, 8),
                ),
              ]
            : const [
                BoxShadow(
                  color: Color(0x18000000),
                  blurRadius: 22,
                  spreadRadius: -4,
                  offset: Offset(0, 8),
                ),
              ],
      ),
      child: ClipPath(
        clipper: const ShapeBorderClipper(shape: StageShape),
        child: GestureDetector(
          onTap: OnTapPreview,
          child: AspectRatio(
            aspectRatio: 16 / 9,
            child: Stack(
              fit: StackFit.expand,
              children: [
                DeviceWallpaper(
                  Bytes: Thumbnail,
                  Online: Online,
                  UseAmbientFallback: true,
                ),
                Positioned(
                  left: 12,
                  top: 12,
                  child: ColorOsFluidBadge(
                    Label: Thumbnail == null
                        ? '默认壁纸'
                        : Online
                        ? '桌面壁纸'
                        : '上次壁纸',
                    DotColor: Online
                        ? const Color(0xFF00CC88)
                        : const Color(0xFF9CA3AF),
                  ),
                ),
              ],
            ),
          ),
        ),
      ),
    );
  }
}
