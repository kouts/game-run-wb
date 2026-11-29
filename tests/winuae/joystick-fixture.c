#include <stdio.h>

int main(void)
{
	FILE *out = fopen("LauncherTest:joystick-launch.txt", "w");
	if (!out)
		return 10;
	fputs("PASS\n", out);
	return fclose(out) != 0;
}
