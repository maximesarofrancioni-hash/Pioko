/* mini_printf.c - snprintf / vsnprintf for the screens (web/screen/fl_ui.c, open-mpk4 gfx.c): Circle links no C
 * library. The formats they use: %d %u %x %c %s %%, with the flags + - 0 and a width. */
#include <stdarg.h>
#include <stddef.h>

int vsnprintf (char *buf, size_t size, const char *fmt, va_list ap)
{
	size_t n = 0;
#define PUT(ch) do { if (n + 1 < size) buf[n] = (ch); n++; } while (0)
	for (; *fmt; fmt++)
	{
		if (*fmt != '%') { PUT (*fmt); continue; }
		int plus = 0, left = 0, zero = 0, width = 0;
		for (;; fmt++)
		{
			if (fmt[1] == '+') plus = 1;
			else if (fmt[1] == '-') left = 1;
			else if (fmt[1] == '0') zero = 1;
			else break;
		}
		while (fmt[1] >= '0' && fmt[1] <= '9') width = width * 10 + (*++fmt - '0');
		char c = *++fmt, tmp[24];
		const char *s = tmp;
		int len = 0;
		if (c == 'd' || c == 'u' || c == 'x')
		{
			unsigned long v;
			int neg = 0;
			if (c == 'd') { int i = va_arg (ap, int); neg = i < 0; v = neg ? 0ul - (unsigned long) i : (unsigned long) i; }
			else v = va_arg (ap, unsigned);
			char d[16]; int k = 0;
			unsigned base = c == 'x' ? 16 : 10;
			do { d[k++] = "0123456789abcdef"[v % base]; v /= base; } while (v);
			if (neg) tmp[len++] = '-'; else if (plus && c == 'd') tmp[len++] = '+';
			while (zero && !left && len + k < width) tmp[len++] = '0';
			while (k) tmp[len++] = d[--k];
		}
		else if (c == 'c') tmp[len++] = (char) va_arg (ap, int);
		else if (c == 's') { s = va_arg (ap, const char *); if (!s) s = "(null)"; while (s[len]) len++; }
		else if (c == '%') tmp[len++] = '%';
		else if (!c) break;
		int pad = width > len ? width - len : 0;
		if (!left) while (pad-- > 0) PUT (' ');
		for (int i = 0; i < len; i++) PUT (s[i]);
		if (left) while (pad-- > 0) PUT (' ');
	}
	if (size) buf[n < size ? n : size - 1] = 0;
	return (int) n;
#undef PUT
}

int snprintf (char *buf, size_t size, const char *fmt, ...)
{
	va_list ap;
	va_start (ap, fmt);
	int n = vsnprintf (buf, size, fmt, ap);
	va_end (ap);
	return n;
}
