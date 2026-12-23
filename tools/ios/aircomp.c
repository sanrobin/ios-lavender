/*
 * aircomp: the shader compiler's first run on the phone. Reads QuartzCore's
 * default.metallib, compiles functions of it with swcomp for the Adreno 512
 * and prints, per function: instructions, registers, constants, time and the
 * process's memory. Waits for /private/var/sweet-go-compute like mtldev.
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <mach/mach.h>

#include "swcomp.h"

#define GO "/private/var/sweet-go-compute"
#define LIB "/System/Library/Frameworks/QuartzCore.framework/default.metallib"

static unsigned long
footprint_kb(void)
{
	task_vm_info_data_t vi;
	mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
	if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vi, &n) != KERN_SUCCESS) {
		return 0;
	}
	return (unsigned long)(vi.phys_footprint / 1024);
}

int
main(int argc, char **argv)
{
	setvbuf(stderr, NULL, _IONBF, 0);
	fprintf(stderr, "aircomp: start, footprint %lu KB; waiting for %s\n", footprint_kb(), GO);
	for (int i = 0; i < 1800 && access(GO, 0) != 0; i++) {
		sleep(1);
	}
	unlink(GO);
	int fd = open(argc > 1 ? argv[1] : LIB, O_RDONLY);
	struct stat st;
	if (fd < 0 || fstat(fd, &st) != 0) {
		fprintf(stderr, "aircomp: cannot open the library\n");
		return 1;
	}
	void *lib = malloc((size_t)st.st_size);
	if (!lib || read(fd, lib, (size_t)st.st_size) != st.st_size) {
		fprintf(stderr, "aircomp: cannot read the library\n");
		return 1;
	}
	close(fd);
	int n = swc_library_functions(lib, (size_t)st.st_size);
	fprintf(stderr, "aircomp: %lld bytes, %d functions, footprint %lu KB\n", (long long)st.st_size, n, footprint_kb());
	static const char *const pick[] = {
		"attachment_clear_frag_lpf", "std_vert0_lpf", "path_blit_frag_lpf", "fixed_vert_lpf_spc", "upsample_frag_lpf",
		"narrow_blur_7_frag_lpf", "fixed_frag_lph_cpf",
	};
	int ok = 0, bad = 0;
	for (unsigned i = 0; i < sizeof(pick) / sizeof(pick[0]); i++) {
		struct swc_result r;
		if (swc_compile(lib, (size_t)st.st_size, pick[i], NULL, 0, 512, &r) == 0) {
			ok++;
			fprintf(stderr, "aircomp: %s: stage %d, %u dwords, %u instrs (%u nops), regs %d/%d, constlen %u, %llu us, footprint %lu KB, first %08x %08x\n",
			    pick[i], r.stage, r.ndwords, r.instrs, r.nops, r.max_reg + 1, r.max_half_reg + 1, r.constlen,
			    (unsigned long long)r.usec, footprint_kb(), r.ndwords ? r.words[0] : 0, r.ndwords > 1 ? r.words[1] : 0);
			swc_free(&r);
		} else {
			bad++;
			fprintf(stderr, "aircomp: %s: FAILED: %s\n", pick[i], r.err);
		}
	}
	fprintf(stderr, "aircomp: done: %d compiled, %d failed%s\n", ok, bad, bad == 0 ? ": THE SHADER COMPILER RUNS ON THE PHONE" : "");
	for (;;) {
		sleep(3600);
	}
}
