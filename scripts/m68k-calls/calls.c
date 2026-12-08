/* Enable GNU as branch relaxation for direct calls in the pinned m68k GCC.
 * This plugin runs in the compiler process on the build host. The 68000 has
 * a 16-bit BSR, and GAS can use an absolute JSR when the target is farther.
 * Register-indirect calls and library-vector calls keep their normal ABI. */
#include <stdbool.h>
#include <stddef.h>

#include "calls-api.h"
#include "plugin-version.h"

int plugin_is_GPL_compatible;

static void select_branch_templates(void *gcc_data, void *user_data)
{
	(void)gcc_data;
	(void)user_data;
	m68k_symbolic_call_var = M68K_SYMBOLIC_CALL_JSR;
	m68k_symbolic_call = "jbsr %c0";
	m68k_symbolic_jump = "jra %c0";
}

int plugin_init(struct plugin_name_args *info, struct plugin_gcc_version *version)
{
	if (!plugin_default_version_check(version, &gcc_version))
		return 1;
	register_callback(info->base_name, PLUGIN_START_UNIT, select_branch_templates, NULL);
	return 0;
}
