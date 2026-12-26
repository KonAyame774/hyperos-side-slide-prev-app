#!/system/bin/sh
# Cycles SideSlideHold trigger delay presets (for Magisk users without WebUI).
# KernelSU / KernelSU Next / APatch / KSUWebUI users can use the graphical WebUI.

KEY="side_slide_prev_app_delay_ms"
CUR="$(settings get global "$KEY" 2>/dev/null | tr -d '[:space:]')"

case "$CUR" in
  250|""|null) NEXT=500 ;;
  500) NEXT=750 ;;
  750) NEXT=1000 ;;
  1000) NEXT=50 ;;
  50) NEXT=150 ;;
  *) NEXT=250 ;;
esac

settings put global "$KEY" "$NEXT"
FALLBACK=$((NEXT + 400))

echo "=========================================="
echo " HyperOS Side Slide Prev App"
echo "=========================================="
echo " Previous delay : ${CUR:-250 (default)} ms"
echo " New hold delay : ${NEXT} ms (fallback ${FALLBACK} ms)"
echo " Active immediately — no reboot required."
echo ""
echo " Tip: Open module WebUI in KernelSU / APatch / KSUWebUI"
echo "      for stepless slider control (50~2000 ms),"
echo "      or run: settings put global $KEY <ms>"
echo "=========================================="
