#include <limits.h>
#include <stdarg.h>

#include "formatText.h"

struct Output
{
	char *text;
	size_t room;
	FILE *file;
};

static int putByte(struct Output *out, unsigned char byte)
{
	if (out->file)
		return fputc(byte, out->file) != EOF;
	if (!out->room)
		return 0;
	*out->text++ = byte;
	out->room--;
	return 1;
}

static const char *numberText(char *end, unsigned long value, int negative)
{
	*--end = '\0';
	do {
		unsigned long quotient = value / 10UL;
		*--end = '0' + (value - quotient * 10UL);
		value = quotient;
	} while (value);
	if (negative)
		*--end = '-';
	return end;
}

static int render(struct Output *out, const char *format, va_list args)
{
	while (*format)
	{
		unsigned char byte = *format++;
		if (byte == '%' && *format != '%')
		{
			const char *part;
			char number[sizeof(unsigned long) * CHAR_BIT / 3 + 3];
			if (*format == 's')
				part = va_arg(args, const char *);
			else
			{
				int wide = *format == 'l';
				if (wide)
					format++;
				if (*format == 'd')
				{
					long value = wide ? va_arg(args, long) : va_arg(args, int);
					part = numberText(number + sizeof(number),
						value < 0 ? 0UL - (unsigned long)value : (unsigned long)value, value < 0);
				}
				else if (wide && *format == 'u')
					part = numberText(number + sizeof(number), va_arg(args, unsigned long), 0);
				else
					return -1;
			}
			format++;
			while (*part)
				if (!putByte(out, *part++))
					return -1;
			continue;
		}
		if (byte == '%')
			format++;
		if (!putByte(out, byte))
			return -1;
	}
	return 0;
}

void formatText(char *text, size_t capacity, const char *format, ...)
{
	if (!capacity)
		return;

	struct Output out = { text, capacity - 1, NULL };
	va_list args;
	va_start(args, format);
	render(&out, format, args);
	va_end(args);
	*out.text = '\0';
}

int formatFile(FILE *file, const char *format, ...)
{
	struct Output out = { NULL, 0, file };
	va_list args;
	va_start(args, format);
	int status = render(&out, format, args);
	va_end(args);
	return status;
}
