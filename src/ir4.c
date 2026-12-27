/*
 * IR4th backend for lcc: emits IR4th source (.ir4) requiring "c.ir4".
 * Targets: ir4 (16-bit), ir4/32 (32-bit), ir4/64 (64-bit).
 */
#include "c.h"

#define I(f) ir4_##f

static char rcsid[] = "$Id$";

static int word_bytes = 2;
static int ptr_bytes = 2;
static const char *tu_prefix = "";
static int cur_seg = 0;
static Symbol cur_global = NULL;
static int in_data_block = 0;
static int prog_started = 0;

#define MAX_CALL_ARGS 64

static const char *icall_arg_types[MAX_CALL_ARGS];
static int icall_arg_ops[MAX_CALL_ARGS];
static int icall_arg_sizes[MAX_CALL_ARGS];
static int icall_arg_cnt = 0;

static int icall_spill_offs[MAX_CALL_ARGS];
static const char *icall_spill_loads[MAX_CALL_ARGS];
static int icall_spill_cnt = 0;
static int icall_spill_pos = 0;

static int cur_fn_is_va = 0;
static int cur_fn_oldstyle = 0;
static int cur_fn_spill_base = 0;
static int cur_fn_spill_max = 0;
static int gen_spill_pos = 0;
static int cur_fn_va_base = 0;
static int cur_fn_va_max = 0;

#define MAX_SCALAR_LOCALS 100
#define SCALAR_NONE    0U
#define SCALAR_LOCAL   1U
#define SCALAR_DEMOTED 2U

static Symbol cur_scalars[MAX_SCALAR_LOCALS];
static int cur_scalar_writes[MAX_SCALAR_LOCALS];
static int cur_scalar_reads[MAX_SCALAR_LOCALS];
static int cur_scalar_cnt = 0;
static int cur_param_cnt = 0;

typedef struct {
	char *data;
	size_t len;
	size_t cap;
} StrBuf;

static StrBuf fwd_buf;
static StrBuf lit_buf;
static StrBuf bss_buf;
static StrBuf data_buf;
static StrBuf code_buf;
static StrBuf fn_buf;
static StrBuf *cur_buf = &code_buf;

static Symbol fwd_emitted[256];
static int fwd_emitted_cnt = 0;

static void sb_append(StrBuf *sb, const char *s) {
	size_t n = strlen(s);
	if (sb->len + n + 1 > sb->cap) {
		size_t new_cap = sb->cap ? sb->cap * 2 : 4096;
		while (new_cap < sb->len + n + 1) new_cap *= 2;
		sb->data = (char *)realloc(sb->data, new_cap);
		sb->cap = new_cap;
	}
	memcpy(sb->data + sb->len, s, n);
	sb->len += n;
	sb->data[sb->len] = '\0';
}

static void sb_printf(StrBuf *sb, const char *fmt, ...) {
	va_list ap;
	char buf[4096];
	va_start(ap, fmt);
	vsprintf(buf, fmt, ap);
	va_end(ap);
	sb_append(sb, buf);
}

static void ir4_printf(const char *fmt, ...) {
	va_list ap;
	char buf[4096];
	va_start(ap, fmt);
	vsprintf(buf, fmt, ap);
	va_end(ap);
	sb_append(cur_buf, buf);
}

static StrBuf *seg_buf(void) {
	if (cur_seg == LIT && cur_global && cur_global->generated) return &lit_buf;
	if (cur_seg == BSS) return &bss_buf;
	return &data_buf;
}

static void sb_flush(StrBuf *sb) {
	if (sb->data && sb->len > 0) {
		fputs(sb->data, stdout);
	}
	free(sb->data);
	sb->data = NULL;
	sb->len = sb->cap = 0;
}

static const char *ir4_label(const char *s) {
	if (!s) return "L0";
	if (s[0] == '$') return stringf("L_%s%s", tu_prefix, s + 1);
	return s;
}

static const char *ir4_symname(Symbol p) {
	if (!p || !p->x.name) return "sym_0";
	if (p->x.name[0] == '$') return stringf("L_%s%s", tu_prefix, p->x.name + 1);
	return p->x.name;
}

static void close_global(void) {
	if (in_data_block) {
		sb_append(seg_buf(), "end\n");
		in_data_block = 0;
	}
	cur_global = NULL;
}

static void ensure_data_block(void) {
	if (!in_data_block && cur_global) {
		sb_printf(seg_buf(), "data %s\n", ir4_symname(cur_global));
		in_data_block = 1;
	}
}

static const char *ir4_type_str(Type ty) {
	int op = ttob(ty);
	int ot = optype(op);
	int os = opsize(op);

	if (ot == F) return ":f";
	if (ot == P) return ":a";
	if (word_bytes == 2 && (ot == I || ot == U) && os == 4) return ":i32";
	return ":i";
}

static const char *ir4_load_op(int op) {
	int ot = optype(op);
	int os = opsize(op);

	if (ot == F) return "f@";
	if (ot == P) return "a@";
	if (os == 1) return (ot == I) ? "i8@" : "u8@";
	if (os == 2) {
		if (word_bytes == 2) return "@";
		return (ot == I) ? "i16@" : "u16@";
	}
	if (os == 4) {
		if (word_bytes == 2) return "i32@";
		return "@";
	}
	return "@";
}

static const char *ir4_store_op(int op) {
	int ot = optype(op);
	int os = opsize(op);

	if (ot == F) return "f!";
	if (ot == P) return "a!";
	if (os == 1) return "i8!";
	if (os == 2) return (word_bytes == 2) ? "!" : "i16!";
	if (os == 4) return (word_bytes == 2) ? "i32!" : "!";
	return "!";
}

static int is_i32_op(int op) {
	return word_bytes == 2 && (optype(op) == I || optype(op) == U) && opsize(op) == 4;
}

static int is_native_scalar(Type ty) {
	int op, ot, os;
	if (!ty || isvolatile(ty)) return 0;
	ty = unqual(ty);
	if (!isscalar(ty)) return 0;
	op = ttob(ty);
	ot = optype(op);
	os = opsize(op);
	if (ot == P) return 1;
	if (ot == F) return IR->floatmetric.size == IR->doublemetric.size;
	if (ot == I || ot == U) {
		if (os <= word_bytes) return 1;
		if (word_bytes == 2 && os == 4) return 1;
	}
	return 0;
}

static int param_types_compat(Type cty, Type aty) {
	int cop, aop, cot, aot;
	if (cty == aty) return is_native_scalar(cty);
	if (!is_native_scalar(cty) || !is_native_scalar(aty)) return 0;
	cop = ttob(unqual(cty));
	aop = ttob(unqual(aty));
	cot = optype(cop);
	aot = optype(aop);
	return (cot == I || cot == U) && (aot == I || aot == U) &&
	       opsize(cop) == word_bytes && opsize(aop) < word_bytes;
}

static int scalar_op_matches(Type ty, int op) {
	int sop = ttob(unqual(ty));
	int sot = optype(sop), sos = opsize(sop);
	int ot = optype(op), os = opsize(op);
	if (sos != os) return 0;
	if (sot == ot) return 1;
	if (sos >= word_bytes && (sot == I || sot == U) && (ot == I || ot == U)) return 1;
	return 0;
}

static int is_val_cmp(Node n) {
	int g;
	if (!n || n->syms[0] != NULL) return 0;
	g = generic(n->op);
	return g == EQ || g == NE || g == LT || g == LE || g == GT || g == GE;
}

static int node_val_size(Node n) {
	return is_val_cmp(n) ? word_bytes : opsize(n->op);
}

static int node_is_i32(Node n) {
	return !is_val_cmp(n) && is_i32_op(n->op);
}

static int rhs_already_narrowed(Node rhs, int sot, int sos) {
	int g = generic(rhs->op);
	int rot = optype(rhs->op);
	int ros = opsize(rhs->op);
	if (is_val_cmp(rhs))
		return 1;
	if (g == CNST) {
		if (sot == U) {
			unsigned long maxv = (sos == 1) ? 0xFFUL : 0xFFFFUL;
			if (rot == U) return (unsigned long)rhs->syms[0]->u.c.v.u <= maxv;
			if (rot == I) return rhs->syms[0]->u.c.v.i >= 0 &&
			                     (unsigned long)rhs->syms[0]->u.c.v.i <= maxv;
		} else {
			long minv = (sos == 1) ? -128L : -32768L;
			long maxv = (sos == 1) ? 127L : 32767L;
			if (rot == I) return rhs->syms[0]->u.c.v.i >= minv &&
			                     rhs->syms[0]->u.c.v.i <= maxv;
			if (rot == U) return (unsigned long)rhs->syms[0]->u.c.v.u <= (unsigned long)maxv;
		}
		return 0;
	}
	if ((g == CVI || g == CVU || g == INDIR) && rot == sot && ros == sos)
		return 1;
	return 0;
}

static void check_scalar_uses(Node n) {
	int g;
	if (!n) return;
	g = generic(n->op);
	if (g == INDIR && n->kids[0] &&
	    (generic(n->kids[0]->op) == ADDRL || generic(n->kids[0]->op) == ADDRF)) {
		Symbol s = n->kids[0]->syms[0];
		if (s->x.eaddr == SCALAR_LOCAL) {
			if (!scalar_op_matches(s->type, n->op))
				s->x.eaddr = SCALAR_DEMOTED;
			return;
		}
	}
	if (g == ASGN && optype(n->op) != B && n->kids[0] &&
	    (generic(n->kids[0]->op) == ADDRL || generic(n->kids[0]->op) == ADDRF)) {
		Symbol s = n->kids[0]->syms[0];
		if (s->x.eaddr == SCALAR_LOCAL) {
			if (!scalar_op_matches(s->type, n->op))
				s->x.eaddr = SCALAR_DEMOTED;
			check_scalar_uses(n->kids[1]);
			return;
		}
	}
	if ((g == ADDRL || g == ADDRF) && n->syms[0]->x.eaddr == SCALAR_LOCAL) {
		n->syms[0]->x.eaddr = SCALAR_DEMOTED;
		return;
	}
	check_scalar_uses(n->kids[0]);
	check_scalar_uses(n->kids[1]);
}

static void emit_int_narrow(int ot, int os) {
	if (os == 1) {
		ir4_printf(ot == I ? " sext" : " 255 and");
	} else if (os == 2 && word_bytes > 2) {
		if (ot == I) {
			int sh = (word_bytes - 2) * 8;
			ir4_printf(" %d << %d >>", sh, sh);
		} else {
			ir4_printf(" 65535 and");
		}
	} else if (os == 4 && word_bytes > 4) {
		int sh = (word_bytes - 4) * 8;
		ir4_printf(ot == I ? " %d << %d >>" : " %d << %d u>>", sh, sh);
	}
}

static int node_has_call(Node n) {
	if (!n) return 0;
	if (generic(n->op) == CALL) return 1;
	return node_has_call(n->kids[0]) || node_has_call(n->kids[1]);
}

static int is_branch_or_label(Node n) {
	int g = generic(n->op);
	if (g == LABEL || g == JUMP)
		return 1;
	if (g == EQ || g == NE || g == LT || g == LE || g == GT || g == GE)
		return n->syms[0] != NULL;
	return 0;
}

static int has_call_before_branch(Node q) {
	Node r;
	for (r = q->link; r; r = r->link) {
		if (node_has_call(r)) return 1;
		if (is_branch_or_label(r)) return 0;
	}
	return 0;
}

static void arg_stack_info(Node p, const char **type_out, const char **load_out,
                           const char **store_out, int *size_out, int *align_out) {
	int op = p->op;
	int ot = optype(op);
	int al;
	if (ot == F) {
		*type_out = ":f";
		*load_out = "f@";
		*store_out = "f!";
		*size_out = IR->floatmetric.size;
		al = IR->floatmetric.align;
	} else if (ot == P) {
		*type_out = ":a";
		*load_out = "a@";
		*store_out = "a!";
		*size_out = IR->ptrmetric.size;
		al = IR->ptrmetric.align;
	} else if (is_i32_op(op)) {
		*type_out = ":i32";
		*load_out = "i32@";
		*store_out = "i32!";
		*size_out = 4;
		al = IR->longmetric.align;
	} else {
		*type_out = ":i";
		*load_out = "@";
		*store_out = "!";
		*size_out = word_bytes;
		al = IR->intmetric.align;
	}
	if (al < 1) al = 1;
	*align_out = al;
}

static void reload_spilled_args(void) {
	int k;
	for (k = 0; k < icall_spill_cnt; k++) {
		int off = cur_fn_spill_base + icall_spill_offs[k];
		if (off == 0)
			ir4_printf(" _locals %s", icall_spill_loads[k]);
		else
			ir4_printf(" _locals %d a+ %s", off, icall_spill_loads[k]);
	}
	icall_spill_cnt = 0;
	icall_spill_pos = 0;
}

static void I(segment)(int n) {
	if (cur_seg != n) {
		close_global();
		cur_seg = n;
	}
}

static void I(address)(Symbol q, Symbol p, long n) {
	assert(p->x.eaddr == SCALAR_NONE);
	if (p->scope == GLOBAL || p->sclass == STATIC || p->sclass == EXTERN) {
		long total = (long)p->x.offset + n;
		const char *base = ir4_symname(p);
		if (p->x.offset != 0) {
			const char *sp = strchr(base, ' ');
			if (sp) base = stringn(base, (int)(sp - base));
		}
		if (total == 0) {
			q->x.name = (char *)base;
		} else if (word_bytes == 2 && ptr_bytes == 3 &&
		           (total < -32768L || total > 32767L)) {
			q->x.name = stringf("%s %D:i32 a32+", base, total);
		} else {
			q->x.name = stringf("%s %D a+", base, total);
		}
		q->x.offset = (int)total;
	} else {
		q->x.offset = p->x.offset + (int)n;
		q->x.name = stringd(q->x.offset);
	}
	q->x.eaddr = SCALAR_NONE;
}

static void format_fn_sig(char *out, Symbol f, Symbol params[], Type *proto, int is_va, Type rty) {
	int i;
	size_t pos = (size_t)sprintf(out, "%s (", ir4_symname(f));
	if (params) {
		for (i = 0; params[i]; i++)
			pos += (size_t)sprintf(out + pos, " p%d %s", i, ir4_type_str(params[i]->type));
	} else {
		if (isstruct(rty))
			pos += (size_t)sprintf(out + pos, " p_ret :a");
		if (proto) {
			for (i = 0; proto[i] && proto[i] != voidtype; i++)
				pos += (size_t)sprintf(out + pos, " p%d %s", i,
				                       isstruct(proto[i]) ? ":a" : ir4_type_str(proto[i]));
		}
	}
	if (is_va)
		pos += (size_t)sprintf(out + pos, " p_va :a");
	if (rty != voidtype && !isstruct(rty))
		pos += (size_t)sprintf(out + pos, " -> %s", ir4_type_str(rty));
	sprintf(out + pos, " )");
}

static void emit_fwd_for(Symbol p) {
	int i;
	char sig[1024];
	if (!p || !isfunc(p->type)) return;
	for (i = 0; i < fwd_emitted_cnt; i++) {
		if (fwd_emitted[i] == p) return;
	}
	if (fwd_emitted_cnt < 256) {
		fwd_emitted[fwd_emitted_cnt++] = p;
	}
	format_fn_sig(sig, p, NULL, p->type->u.f.proto, variadic(p->type), freturn(p->type));
	sb_printf(&fwd_buf, "fwd %s\n", sig);
}

static void I(defaddress)(Symbol p) {
	if (p && isfunc(p->type)) {
		emit_fwd_for(p);
	}
	ensure_data_block();
	sb_printf(seg_buf(), "  & %s\n", ir4_symname(p));
}

static void emit_defconst_u64(StrBuf *sb, unsigned long u, int sign_ext) {
	unsigned long lo = u & 0xFFFFFFFFUL;
	unsigned long hi = (sizeof(u) > 4) ? (((u >> 16) >> 16) & 0xFFFFFFFFUL)
	                                   : (sign_ext ? 0xFFFFFFFFUL : 0UL);
	sb_printf(sb, "  %lu:i32\n  %lu:i32\n", lo, hi);
}

static void I(defconst)(int suffix, int size, Value v) {
	StrBuf *sb = seg_buf();
	switch (suffix) {
	case I:
		ensure_data_block();
		if (size == 1) sb_printf(sb, "  %d:i8\n", (int)(signed char)v.i);
		else if (size == 2) sb_printf(sb, "  %d:i16\n", (int)(short)v.i);
		else if (size == 8) emit_defconst_u64(sb, (unsigned long)v.i, v.i < 0);
		else sb_printf(sb, "  %ld:i32\n", (long)v.i);
		return;
	case U:
		ensure_data_block();
		if (size == 1) sb_printf(sb, "  %u:i8\n", (unsigned)(unsigned char)v.u);
		else if (size == 2) sb_printf(sb, "  %u:i16\n", (unsigned)(unsigned short)v.u);
		else if (size == 8) emit_defconst_u64(sb, (unsigned long)v.u, 0);
		else sb_printf(sb, "  %lu:i32\n", (unsigned long)v.u);
		return;
	case P:
		ensure_data_block();
		if (size == 2) sb_printf(sb, "  %lu:i16\n", (unsigned long)v.p);
		else if (size == 3) {
			unsigned long u = (unsigned long)v.p;
			sb_printf(sb, "  %u:i8\n  %u:i8\n  %u:i8\n",
			          (unsigned)(u & 0xFF), (unsigned)((u >> 8) & 0xFF),
			          (unsigned)((u >> 16) & 0xFF));
		} else if (size == 8) {
			emit_defconst_u64(sb, (unsigned long)v.p, 0);
		} else sb_printf(sb, "  %lu:i32\n", (unsigned long)v.p);
		return;
	case F:
		if (cur_global && !in_data_block) {
			char buf[64];
			char *s;
			int has_dot = 0;
			sprintf(buf, "%.17g", (double)v.d);
			for (s = buf; *s; s++) {
				if (*s == '.' || *s == 'e' || *s == 'E') { has_dot = 1; break; }
			}
			sb_printf(&lit_buf, "var %s :bytes 8\ninit\n  %s%s %s f!\nend\n",
			          ir4_symname(cur_global), buf, has_dot ? "" : ".0",
			          ir4_symname(cur_global));
			cur_global = NULL;
		} else if (size == 4) {
			float f = (float)v.d;
			unsigned u = 0;
			ensure_data_block();
			memcpy(&u, &f, 4);
			sb_printf(sb, "  %u:i32\n", u);
		} else {
			double d = v.d;
			unsigned *p = (unsigned *)&d;
			ensure_data_block();
			sb_printf(sb, "  %u:i32\n", p[swap]);
			sb_printf(sb, "  %u:i32\n", p[1 - swap]);
		}
		return;
	}
	assert(0);
}

static void I(defstring)(int len, char *str) {
	StrBuf *sb = seg_buf();
	int i;
	ensure_data_block();
	sb_append(sb, "  \"");
	for (i = 0; i < len; i++) {
		unsigned char c = (unsigned char)str[i];
		if (c == '\n') sb_append(sb, "\\n");
		else if (c == '\r') sb_append(sb, "\\r");
		else if (c == '\t') sb_append(sb, "\\t");
		else if (c == '\0') sb_append(sb, "\\0");
		else if (c == '\\') sb_append(sb, "\\\\");
		else if (c == '"') sb_append(sb, "\\\"");
		else if (c >= 32 && c < 127) sb_printf(sb, "%c", c);
		else sb_printf(sb, "\"\n  %u:i8\n  \"", (unsigned)c);
	}
	sb_append(sb, "\"\n");
}

static void I(defsymbol)(Symbol p) {
	if (p->scope == CONSTANTS) {
		switch (optype(ttob(p->type))) {
		case I: p->x.name = stringf("%D", p->u.c.v.i); break;
		case U: p->x.name = stringf("%U", p->u.c.v.u); break;
		case P: p->x.name = stringf("%U", p->u.c.v.p); break;
		case F: p->x.name = stringf("%g", p->u.c.v.d); break;
		default: p->x.name = "0"; break;
		}
	} else if (p->scope >= LOCAL && p->sclass == STATIC) {
		p->x.name = stringf("L_%s%d", tu_prefix, genlabel(1));
	} else if (p->scope == LABELS || p->generated) {
		p->x.name = stringf("L_%s%s", tu_prefix, p->name);
	} else if (p->scope == GLOBAL && p->sclass == STATIC) {
		p->x.name = stringf("%s%s", tu_prefix, p->name);
	} else {
		p->x.name = p->name;
	}
}

static void emit_float_lit(double d) {
	char buf[64];
	char *s;
	int has_dot_or_e = 0;
	sprintf(buf, "%.17g", d);
	for (s = buf; *s; s++) {
		if (*s == '.' || *s == 'e' || *s == 'E') {
			has_dot_or_e = 1;
			break;
		}
	}
	if (has_dot_or_e)
		ir4_printf(" %s", buf);
	else
		ir4_printf(" %s.0", buf);
}

static void emit_node(Node p);

static int is_ptr_val(Node n) {
	if (!n) return 0;
	if (optype(n->op) == P) return 1;
	if (generic(n->op) == CVP) return 1;
	return 0;
}

static int is_ptr_or_null_cnst(Node n) {
	if (!n) return 0;
	if (is_ptr_val(n)) return 1;
	if (generic(n->op) == CNST &&
	    ((optype(n->op) == U && n->syms[0]->u.c.v.u == 0) ||
	     (optype(n->op) == I && n->syms[0]->u.c.v.i == 0)))
		return 1;
	return 0;
}

static int is_int_zero(Node n) {
	if (!n || generic(n->op) != CNST) return 0;
	if (optype(n->op) == I) return n->syms[0]->u.c.v.i == 0;
	if (optype(n->op) == U) return n->syms[0]->u.c.v.u == 0;
	return 0;
}

static void emit_i64_lit(unsigned long u, int sign_ext) {
	unsigned long lo = u & 0xFFFFFFFFUL;
	unsigned long hi = (sizeof(u) > 4) ? (((u >> 16) >> 16) & 0xFFFFFFFFUL)
	                                   : (sign_ext ? 0xFFFFFFFFUL : 0UL);
	if (hi == 0 && (lo & 0x80000000UL) == 0) {
		ir4_printf(" %lu", lo);
	} else if (hi == 0xFFFFFFFFUL && (lo & 0x80000000UL) != 0) {
		ir4_printf(" %ld", (long)(int)lo);
	} else if (hi == 0) {
		ir4_printf(" %lu 32 << 32 u>>", lo);
	} else if (lo == 0) {
		ir4_printf(" %lu 32 <<", hi);
	} else if ((lo & 0x80000000UL) == 0) {
		ir4_printf(" %lu 32 << %lu or", hi, lo);
	} else {
		ir4_printf(" %lu 32 << %lu 32 << 32 u>> or", hi, lo);
	}
}

static void emit_as_ptr(Node n) {
	if (generic(n->op) == CVP) {
		emit_node(n->kids[0]);
	} else if (generic(n->op) == CNST) {
		unsigned long vp = (optype(n->op) == P)
		                       ? (unsigned long)n->syms[0]->u.c.v.p
		                       : (unsigned long)n->syms[0]->u.c.v.u;
		if (ptr_bytes == 2)
			vp &= 0xFFFFUL;
		else if (ptr_bytes == 3)
			vp &= 0xFFFFFFUL;
		else if (ptr_bytes == 4)
			vp &= 0xFFFFFFFFUL;
		if (vp <= 0xFFFFFFFFUL)
			ir4_printf(" $%lx:a", vp);
		else {
			emit_i64_lit(vp, 0);
			ir4_printf(" i>a");
		}
	} else {
		emit_node(n);
		if (optype(n->op) != P)
			ir4_printf(is_i32_op(n->op) ? " __c_u322a" : " i>a");
	}
}

static int is_proto_arg_self_narrow(Symbol lsym, Node rhs) {
	Node r = rhs;
	if (cur_fn_oldstyle) return 0;
	while (r && (generic(r->op) == CVI || generic(r->op) == CVU) &&
	       !is_i32_op(r->op) && r->kids[0]) {
		r = r->kids[0];
	}
	if (!r || generic(r->op) != INDIR || !r->kids[0] ||
	    generic(r->kids[0]->op) != ADDRF)
		return 0;
	{
		Symbol rsym = r->kids[0]->syms[0];
		return rsym != lsym && rsym->x.eaddr == SCALAR_LOCAL &&
		       strcmp(lsym->x.name, rsym->x.name) == 0;
	}
}

static void emit_node(Node p) {
	int op = p->op;
	int g = generic(op);
	int ot = optype(op);
	int os = opsize(op);

	switch (specific(op)) {
	case ASGN+B:
		emit_node(p->kids[0]);
		if (generic(p->kids[1]->op) == INDIR)
			emit_node(p->kids[1]->kids[0]);
		else
			emit_node(p->kids[1]);
		ir4_printf(" %u memcpy", p->syms[0]->u.c.v.u);
		return;
	case RET+V:
		ir4_printf(" return");
		return;
	}

	switch (g) {
	case CNST:
		if (ot == F) {
			emit_float_lit(p->syms[0]->u.c.v.d);
		} else if (ot == P) {
			unsigned long vp = (unsigned long)p->syms[0]->u.c.v.p;
			if (ptr_bytes == 2)
				vp &= 0xFFFFUL;
			else if (ptr_bytes == 3)
				vp &= 0xFFFFFFUL;
			else if (ptr_bytes == 4)
				vp &= 0xFFFFFFFFUL;
			if (vp <= 0xFFFFFFFFUL)
				ir4_printf(" $%lx:a", vp);
			else {
				emit_i64_lit(vp, 0);
				ir4_printf(" i>a");
			}
		} else if (is_i32_op(op)) {
			if (ot == U)
				ir4_printf(" %lu:i32", (unsigned long)p->syms[0]->u.c.v.u);
			else
				ir4_printf(" %ld:i32", (long)p->syms[0]->u.c.v.i);
		} else if (word_bytes == 8) {
			if (ot == U)
				emit_i64_lit((unsigned long)p->syms[0]->u.c.v.u, 0);
			else
				emit_i64_lit((unsigned long)p->syms[0]->u.c.v.i,
				             p->syms[0]->u.c.v.i < 0);
		} else {
			if (ot == U)
				ir4_printf(" %lu", (unsigned long)p->syms[0]->u.c.v.u);
			else
				ir4_printf(" %ld", (long)p->syms[0]->u.c.v.i);
		}
		return;
	case ADDRG:
		if (isfunc(p->syms[0]->type))
			ir4_printf(" & %s", ir4_symname(p->syms[0]));
		else
			ir4_printf(" %s", ir4_symname(p->syms[0]));
		return;
	case ADDRF:
	case ADDRL:
		assert(p->syms[0]->x.eaddr == SCALAR_NONE);
		if (p->syms[0]->x.offset == 0)
			ir4_printf(" _locals");
		else
			ir4_printf(" _locals %ld a+", (long)p->syms[0]->x.offset);
		return;
	case LABEL:
		ir4_printf("\n:: %s\n ", ir4_symname(p->syms[0]));
		return;
	case INDIR:
		if ((generic(p->kids[0]->op) == ADDRL || generic(p->kids[0]->op) == ADDRF) &&
		    p->kids[0]->syms[0]->x.eaddr == SCALAR_LOCAL) {
			ir4_printf(" %s", p->kids[0]->syms[0]->x.name);
			return;
		}
		emit_node(p->kids[0]);
		ir4_printf(" %s", ir4_load_op(op));
		return;
	case ASGN: {
		Node rhs = p->kids[1];
		if ((generic(p->kids[0]->op) == ADDRL || generic(p->kids[0]->op) == ADDRF) &&
		    p->kids[0]->syms[0]->x.eaddr == SCALAR_LOCAL) {
			Symbol lsym = p->kids[0]->syms[0];
			int sop = ttob(unqual(lsym->type));
			int sot = optype(sop), sos = opsize(sop);
			int needs_narrow = ((sot == I || sot == U) && sos < word_bytes &&
			                    !rhs_already_narrowed(rhs, sot, sos));
			if (is_proto_arg_self_narrow(lsym, rhs)) {
				return;
			}
			if (!needs_narrow && generic(rhs->op) == INDIR && rhs->kids[0] &&
			    (generic(rhs->kids[0]->op) == ADDRL || generic(rhs->kids[0]->op) == ADDRF) &&
			    rhs->kids[0]->syms[0]->x.eaddr == SCALAR_LOCAL &&
			    strcmp(lsym->x.name, rhs->kids[0]->syms[0]->x.name) == 0) {
				return;
			}
			emit_node(rhs);
			if (needs_narrow)
				emit_int_narrow(sot, sos);
			ir4_printf(" -> %s", lsym->x.name);
			return;
		}
		if ((ot == I || ot == U) && os < word_bytes &&
		    (generic(rhs->op) == CVI || generic(rhs->op) == CVU) &&
		    opsize(rhs->op) == os && !is_i32_op(rhs->kids[0]->op)) {
			rhs = rhs->kids[0];
		}
		emit_node(rhs);
		emit_node(p->kids[0]);
		ir4_printf(" %s", ir4_store_op(op));
		return;
	}
	case ARG: {
		const char *t, *ld, *st;
		int sz, al;
		int same_block = has_call_before_branch(p);
		arg_stack_info(p, &t, &ld, &st, &sz, &al);
		if (same_block && icall_spill_cnt > 0)
			reload_spilled_args();
		emit_node(p->kids[0]);
		if (!same_block && icall_spill_cnt < MAX_CALL_ARGS) {
			int pos = roundup(icall_spill_pos, al);
			int off = cur_fn_spill_base + pos;
			if (off == 0)
				ir4_printf(" _locals %s", st);
			else
				ir4_printf(" _locals %d a+ %s", off, st);
			icall_spill_offs[icall_spill_cnt] = pos;
			icall_spill_loads[icall_spill_cnt] = ld;
			icall_spill_cnt++;
			icall_spill_pos = pos + sz;
		}
		if (icall_arg_cnt < MAX_CALL_ARGS) {
			icall_arg_types[icall_arg_cnt] = t;
			icall_arg_ops[icall_arg_cnt] = op;
			icall_arg_sizes[icall_arg_cnt] = sz;
			icall_arg_cnt++;
		}
		return;
	}
	case CALL:
		if (icall_spill_cnt > 0)
			reload_spilled_args();
		if (generic(p->kids[0]->op) == ADDRG) {
			Symbol fn = p->kids[0]->syms[0];
			const char *fname = ir4_symname(fn);
			if (strcmp(fname, "__ir4_va_ptr") == 0) {
				ir4_printf(cur_fn_is_va ? " p_va" : " 0 i>a");
			} else if (fn->type && isfunc(fn->type) && variadic(fn->type)) {
				Type *proto = fn->type->u.f.proto;
				int fixed_cnt = 0;
				int k;
				if (proto) {
					while (proto[fixed_cnt] && proto[fixed_cnt] != voidtype) fixed_cnt++;
				}
				if (icall_arg_cnt <= fixed_cnt) {
					ir4_printf(" 0 i>a");
				} else {
					int va_offs[MAX_CALL_ARGS];
					int va_pos = 0;
					for (k = fixed_cnt; k < icall_arg_cnt; k++) {
						va_offs[k] = va_pos;
						va_pos += icall_arg_sizes[k];
					}
					if (va_pos > cur_fn_va_max) cur_fn_va_max = va_pos;
					for (k = icall_arg_cnt - 1; k >= fixed_cnt; k--) {
						int off = cur_fn_va_base + va_offs[k];
						if (off == 0)
							ir4_printf(" _locals %s", ir4_store_op(icall_arg_ops[k]));
						else
							ir4_printf(" _locals %d a+ %s", off, ir4_store_op(icall_arg_ops[k]));
					}
					if (cur_fn_va_base == 0) ir4_printf(" _locals");
					else ir4_printf(" _locals %d a+", cur_fn_va_base);
				}
				ir4_printf(" %s", fname);
			} else {
				ir4_printf(" %s", fname);
			}
		} else {
			int k;
			emit_node(p->kids[0]);
			ir4_printf(" (");
			for (k = 0; k < icall_arg_cnt; k++) {
				ir4_printf(" %s", icall_arg_types[k]);
			}
			if (ot != V && ot != B) {
				const char *rt = ":i";
				if (ot == F) rt = ":f";
				else if (ot == P) rt = ":a";
				else if (is_i32_op(op)) rt = ":i32";
				ir4_printf(" -> %s", rt);
			}
			ir4_printf(" )");
		}
		icall_arg_cnt = 0;
		return;
	case JUMP:
		if (generic(p->kids[0]->op) == ADDRG) {
			ir4_printf(" jmp %s", ir4_symname(p->kids[0]->syms[0]));
		} else {
			assert(0);
		}
		return;
	case RET:
		if (ot != B)
			emit_node(p->kids[0]);
		ir4_printf(" return");
		return;
	case BCOM:
		emit_node(p->kids[0]);
		ir4_printf(is_i32_op(op) ? " i32invert" : " invert");
		return;
	case NEG:
		if (ot == F) {
			emit_node(p->kids[0]);
			ir4_printf(" fnegate");
		} else if (is_i32_op(op)) {
			ir4_printf(" 0:i32");
			emit_node(p->kids[0]);
			ir4_printf(" i32-");
		} else {
			ir4_printf(" 0");
			emit_node(p->kids[0]);
			ir4_printf(" -");
		}
		return;
	case CVF:
		emit_node(p->kids[0]);
		if (ot == I || ot == U)
			ir4_printf(is_i32_op(op) ? " f>i32" : " f>i");
		return;
	case CVI:
		emit_node(p->kids[0]);
		if (ot == F) {
			ir4_printf(node_is_i32(p->kids[0]) ? " i32>f" : " i>f");
		} else if (ot == P) {
			ir4_printf(node_is_i32(p->kids[0]) ? " __c_u322a" : " i>a");
		} else if (is_i32_op(op) && node_val_size(p->kids[0]) < 4) {
			ir4_printf(" i>i32");
		} else {
			if (!is_i32_op(op) && word_bytes == 2 && node_val_size(p->kids[0]) == 4)
				ir4_printf(" i32>i");
			if ((ot == I || ot == U) && os < word_bytes &&
			    (node_is_i32(p->kids[0]) || !rhs_already_narrowed(p->kids[0], ot, os)))
				emit_int_narrow(ot, os);
		}
		return;
	case CVU:
		emit_node(p->kids[0]);
		if (ot == F) {
			ir4_printf(node_is_i32(p->kids[0]) ? " i32>f" : " i>f");
		} else if (ot == P) {
			ir4_printf(node_is_i32(p->kids[0]) ? " __c_u322a" : " i>a");
		} else if (is_i32_op(op) && node_val_size(p->kids[0]) < 4) {
			if (generic(p->kids[0]->op) == SUB &&
			    is_ptr_val(p->kids[0]->kids[0]) && is_ptr_val(p->kids[0]->kids[1]))
				ir4_printf(" i>i32");
			else
				ir4_printf(" i>u32");
		} else {
			if (!is_i32_op(op) && word_bytes == 2 && node_val_size(p->kids[0]) == 4)
				ir4_printf(" i32>i");
			if ((ot == I || ot == U) && os < word_bytes &&
			    (node_is_i32(p->kids[0]) || !rhs_already_narrowed(p->kids[0], ot, os)))
				emit_int_narrow(ot, os);
		}
		return;
	case CVP:
		emit_node(p->kids[0]);
		if (is_i32_op(op)) ir4_printf(" __c_a2u32");
		else if (ot == U || ot == I) ir4_printf(" a>i");
		return;
	case ADD:
		if (ot == P && word_bytes == 2 && ptr_bytes == 3) {
			Node ptr_n = (optype(p->kids[0]->op) == P) ? p->kids[0] : p->kids[1];
			Node idx_n = (optype(p->kids[0]->op) == P) ? p->kids[1] : p->kids[0];
			if (generic(idx_n->op) == CNST) {
				long off = (optype(idx_n->op) == U)
				               ? (long)(int)(unsigned int)idx_n->syms[0]->u.c.v.u
				               : (long)idx_n->syms[0]->u.c.v.i;
				emit_node(ptr_n);
				if (off >= -32768L && off <= 32767L) {
					if (off != 0)
						ir4_printf(" %ld a+", off);
				} else {
					ir4_printf(" %ld:i32 a32+", off);
				}
				return;
			}
			if (generic(idx_n->op) == CVI && opsize(idx_n->kids[0]->op) <= 2 &&
			    (optype(idx_n->kids[0]->op) == I || opsize(idx_n->kids[0]->op) == 1)) {
				emit_node(ptr_n);
				emit_node(idx_n->kids[0]);
				ir4_printf(" a+");
				return;
			}
			if (is_i32_op(idx_n->op)) {
				emit_node(ptr_n);
				emit_node(idx_n->kids[0] && (generic(idx_n->op) == CVU || generic(idx_n->op) == CVI) &&
				                  is_i32_op(idx_n->kids[0]->op)
				              ? idx_n->kids[0]
				              : idx_n);
				ir4_printf(" a32+");
				return;
			}
		}
		if (ot == P && optype(p->kids[0]->op) != P) {
			emit_node(p->kids[1]);
			emit_node(p->kids[0]);
		} else {
			emit_node(p->kids[0]);
			emit_node(p->kids[1]);
		}
		if (ot == F) ir4_printf(" f+");
		else if (ot == P) ir4_printf(" a+");
		else if (is_i32_op(op)) ir4_printf(" i32+");
		else ir4_printf(" +");
		return;
	case SUB:
		if (ot != P && !is_i32_op(op) && is_ptr_val(p->kids[0]) && is_ptr_val(p->kids[1])) {
			emit_as_ptr(p->kids[0]);
			emit_as_ptr(p->kids[1]);
			ir4_printf(" adiff");
			return;
		}
		if (ot == P && word_bytes == 2 && ptr_bytes == 3 && is_i32_op(p->kids[1]->op)) {
			Node idx_n = p->kids[1];
			if (generic(idx_n->op) == CNST) {
				long off = (optype(idx_n->op) == U)
				               ? (long)(int)(unsigned int)idx_n->syms[0]->u.c.v.u
				               : (long)idx_n->syms[0]->u.c.v.i;
				emit_node(p->kids[0]);
				if (off >= -32767L && off <= 32768L) {
					if (off != 0)
						ir4_printf(" %ld a+", -off);
				} else {
					ir4_printf(" %ld:i32 a32+", -off);
				}
				return;
			}
			emit_node(p->kids[0]);
			ir4_printf(" 0:i32");
			emit_node(idx_n);
			ir4_printf(" i32- a32+");
			return;
		}
		emit_node(p->kids[0]);
		emit_node(p->kids[1]);
		if (ot == F) ir4_printf(" f-");
		else if (ot == P) ir4_printf(" a-");
		else if (is_i32_op(op)) ir4_printf(" i32-");
		else ir4_printf(" -");
		return;
	case MUL:
		if (ot != F && is_i32_op(op)) {
			Node c = NULL, v = NULL;
			if (generic(p->kids[0]->op) == CNST) { c = p->kids[0]; v = p->kids[1]; }
			else if (generic(p->kids[1]->op) == CNST) { c = p->kids[1]; v = p->kids[0]; }
			if (c) {
				long kv = (ot == U) ? (long)(unsigned long)c->syms[0]->u.c.v.u
				                    : (long)c->syms[0]->u.c.v.i;
				if (kv == 3) {
					emit_node(v);
					ir4_printf(" dup 1 i32<< i32+");
					return;
				}
				if (kv == 6) {
					emit_node(v);
					ir4_printf(" dup 1 i32<< i32+ 1 i32<<");
					return;
				}
				if (kv == 10) {
					emit_node(v);
					ir4_printf(" dup 2 i32<< i32+ 1 i32<<");
					return;
				}
				if (kv == 12) {
					emit_node(v);
					ir4_printf(" dup 1 i32<< i32+ 2 i32<<");
					return;
				}
			}
		}
		emit_node(p->kids[0]);
		emit_node(p->kids[1]);
		if (ot == F) ir4_printf(" f*");
		else if (is_i32_op(op)) ir4_printf(" i32*");
		else ir4_printf(" *");
		return;
	case DIV:
		emit_node(p->kids[0]);
		emit_node(p->kids[1]);
		if (ot == F) ir4_printf(" f/");
		else if (is_i32_op(op)) ir4_printf(ot == U ? " u32/" : " i32/");
		else ir4_printf(ot == U ? " u/" : " /");
		return;
	case MOD:
		emit_node(p->kids[0]);
		emit_node(p->kids[1]);
		if (is_i32_op(op)) ir4_printf(ot == U ? " u32mod" : " i32mod");
		else ir4_printf(ot == U ? " umod" : " mod");
		return;
	case BAND:
		emit_node(p->kids[0]);
		emit_node(p->kids[1]);
		ir4_printf(is_i32_op(op) ? " i32and" : " and");
		return;
	case BOR:
		emit_node(p->kids[0]);
		emit_node(p->kids[1]);
		ir4_printf(is_i32_op(op) ? " i32or" : " or");
		return;
	case BXOR:
		emit_node(p->kids[0]);
		emit_node(p->kids[1]);
		ir4_printf(is_i32_op(op) ? " i32xor" : " xor");
		return;
	case LSH:
		emit_node(p->kids[0]);
		emit_node(p->kids[1]);
		ir4_printf(is_i32_op(op) ? " i32<<" : " <<");
		return;
	case RSH:
		emit_node(p->kids[0]);
		emit_node(p->kids[1]);
		if (is_i32_op(op)) ir4_printf(ot == U ? " u32>>" : " i32>>");
		else ir4_printf(ot == U ? " u>>" : " >>");
		return;
	case EQ: case NE: case LT: case LE: case GT: case GE:
		if (p->syms[0] == NULL) {
			if (ot == P || (ptr_bytes == 3 && os == 3) ||
			    (ptr_bytes == 3 && (is_ptr_val(p->kids[0]) || is_ptr_val(p->kids[1])) &&
			     is_ptr_or_null_cnst(p->kids[0]) && is_ptr_or_null_cnst(p->kids[1]))) {
				emit_as_ptr(p->kids[0]);
				emit_as_ptr(p->kids[1]);
				if (g == EQ) ir4_printf(" a=");
				else if (g == NE) ir4_printf(" a<>");
				else if (g == LT) ir4_printf(" a<");
				else if (g == GT) ir4_printf(" a>");
				else if (g == LE) ir4_printf(" a<=");
				else if (g == GE) ir4_printf(" a>=");
				return;
			}
			emit_node(p->kids[0]);
			emit_node(p->kids[1]);
			if (ot == F) {
				if (g == EQ) ir4_printf(" f=");
				else if (g == NE) ir4_printf(" f<>");
				else if (g == LT) ir4_printf(" f<");
				else if (g == GT) ir4_printf(" f>");
				else if (g == LE) ir4_printf(" f<=");
				else if (g == GE) ir4_printf(" f>=");
			} else if (is_i32_op(op)) {
				if (g == EQ) ir4_printf(" i32=");
				else if (g == NE) ir4_printf(" i32<>");
				else if (g == LT) ir4_printf(ot == U ? " u32<" : " i32<");
				else if (g == GT) ir4_printf(ot == U ? " u32>" : " i32>");
				else if (g == LE) ir4_printf(ot == U ? " u32<=" : " i32<=");
				else if (g == GE) ir4_printf(ot == U ? " u32>=" : " i32>=");
			} else {
				if (g == EQ) ir4_printf(" =");
				else if (g == NE) ir4_printf(" <>");
				else if (g == LT) ir4_printf(ot == U ? " u<" : " <");
				else if (g == GT) ir4_printf(ot == U ? " u>" : " >");
				else if (g == LE) ir4_printf(ot == U ? " u<=" : " <=");
				else if (g == GE) ir4_printf(ot == U ? " u>=" : " >=");
			}
			return;
		}
		if (ot == P || (ptr_bytes == 3 && os == 3) ||
		    (ptr_bytes == 3 && (is_ptr_val(p->kids[0]) || is_ptr_val(p->kids[1])) &&
		     is_ptr_or_null_cnst(p->kids[0]) && is_ptr_or_null_cnst(p->kids[1]))) {
			emit_as_ptr(p->kids[0]);
			emit_as_ptr(p->kids[1]);
			if (g == EQ) ir4_printf(" a<> jz %s", ir4_symname(p->syms[0]));
			else if (g == NE) ir4_printf(" a= jz %s", ir4_symname(p->syms[0]));
			else if (g == LE) ir4_printf(" a> jz %s", ir4_symname(p->syms[0]));
			else if (g == GE) ir4_printf(" a< jz %s", ir4_symname(p->syms[0]));
			else if (g == LT) ir4_printf(" a>= jz %s", ir4_symname(p->syms[0]));
			else if (g == GT) ir4_printf(" a<= jz %s", ir4_symname(p->syms[0]));
			return;
		}
		if (ot != F && !is_i32_op(op) && g == EQ) {
			if (is_int_zero(p->kids[1])) {
				emit_node(p->kids[0]);
				ir4_printf(" jz %s", ir4_symname(p->syms[0]));
				return;
			}
			if (is_int_zero(p->kids[0])) {
				emit_node(p->kids[1]);
				ir4_printf(" jz %s", ir4_symname(p->syms[0]));
				return;
			}
		}
		emit_node(p->kids[0]);
		emit_node(p->kids[1]);
		if (ot == F) {
			if (g == EQ) ir4_printf(" f<> jz %s", ir4_symname(p->syms[0]));
			else if (g == NE) ir4_printf(" f= jz %s", ir4_symname(p->syms[0]));
			else if (g == LE) ir4_printf(" f> jz %s", ir4_symname(p->syms[0]));
			else if (g == GE) ir4_printf(" f< jz %s", ir4_symname(p->syms[0]));
			else if (g == LT) ir4_printf(" f< 0 = jz %s", ir4_symname(p->syms[0]));
			else if (g == GT) ir4_printf(" f> 0 = jz %s", ir4_symname(p->syms[0]));
			return;
		} else if (is_i32_op(op)) {
			if (g == EQ) ir4_printf(" i32<>");
			else if (g == NE) ir4_printf(" i32=");
			else if (g == LT) ir4_printf(ot == U ? " u32>=" : " i32>=");
			else if (g == GT) ir4_printf(ot == U ? " u32<=" : " i32<=");
			else if (g == LE) ir4_printf(ot == U ? " u32>" : " i32>");
			else if (g == GE) ir4_printf(ot == U ? " u32<" : " i32<");
		} else {
			if (g == EQ) ir4_printf(" <>");
			else if (g == NE) ir4_printf(" =");
			else if (g == LT) ir4_printf(ot == U ? " u>=" : " >=");
			else if (g == GT) ir4_printf(ot == U ? " u<=" : " <=");
			else if (g == LE) ir4_printf(ot == U ? " u>" : " >");
			else if (g == GE) ir4_printf(ot == U ? " u<" : " <");
		}
		ir4_printf(" jz %s", ir4_symname(p->syms[0]));
		return;
	}
	assert(0);
}

static int find_scalar_idx(Symbol s) {
	int i;
	if (!s || s->x.eaddr != SCALAR_LOCAL) return -1;
	for (i = 0; i < cur_scalar_cnt; i++) {
		if (cur_scalars[i] == s) return i;
	}
	return -1;
}

static void count_scalar_rw(Node n) {
	int g;
	if (!n) return;
	g = generic(n->op);
	if (g == INDIR && n->kids[0] && generic(n->kids[0]->op) == ADDRL) {
		int idx = find_scalar_idx(n->kids[0]->syms[0]);
		if (idx >= 0) {
			cur_scalar_reads[idx]++;
			return;
		}
	}
	if (g == ASGN && optype(n->op) != B && n->kids[0] &&
	    generic(n->kids[0]->op) == ADDRL) {
		int idx = find_scalar_idx(n->kids[0]->syms[0]);
		if (idx >= 0) {
			cur_scalar_writes[idx]++;
			count_scalar_rw(n->kids[1]);
			return;
		}
	}
	if (g == ADDRL) {
		int idx = find_scalar_idx(n->syms[0]);
		if (idx >= 0) {
			cur_scalar_reads[idx]++;
			cur_scalar_writes[idx]++;
			return;
		}
	}
	count_scalar_rw(n->kids[0]);
	count_scalar_rw(n->kids[1]);
}

static Node *find_leftmost_slot(Node *slot, Symbol target, Node expr, int has_call) {
	Node n;
	int op, g, ot, os;
	if (!slot || !*slot) return NULL;
	n = *slot;
	op = n->op;
	g = generic(op);
	ot = optype(op);
	os = opsize(op);

	if (g == INDIR && n->kids[0] && generic(n->kids[0]->op) == ADDRL &&
	    n->kids[0]->syms[0] == target) {
		return slot;
	}
	switch (g) {
	case ASGN:
		if (ot == B) return NULL;
		return find_leftmost_slot(&n->kids[1], target, expr, has_call);
	case RET:
		if (ot == V || ot == B) return NULL;
		return find_leftmost_slot(&n->kids[0], target, expr, has_call);
	case ARG:
		if (has_call) return NULL;
		return find_leftmost_slot(&n->kids[0], target, expr, has_call);
	case INDIR:
		if (n->kids[0] &&
		    (generic(n->kids[0]->op) == ADDRL || generic(n->kids[0]->op) == ADDRF) &&
		    n->kids[0]->syms[0]->x.eaddr == SCALAR_LOCAL)
			return NULL;
		return find_leftmost_slot(&n->kids[0], target, expr, has_call);
	case BCOM:
	case CVF:
	case CVI:
	case CVP:
		return find_leftmost_slot(&n->kids[0], target, expr, has_call);
	case CVU:
		if (is_i32_op(op) && opsize(n->kids[0]->op) < 4 && generic(expr->op) == SUB)
			return NULL;
		return find_leftmost_slot(&n->kids[0], target, expr, has_call);
	case ADD:
		if (ot == P && optype(n->kids[0]->op) != P)
			return find_leftmost_slot(&n->kids[1], target, expr, has_call);
		return find_leftmost_slot(&n->kids[0], target, expr, has_call);
	case SUB:
	case MUL:
	case DIV:
	case MOD:
	case BAND:
	case BOR:
	case BXOR:
	case LSH:
	case RSH:
		return find_leftmost_slot(&n->kids[0], target, expr, has_call);
	case EQ: case NE: case LT: case LE: case GT: case GE:
		if (ot == P || (ptr_bytes == 3 && os == 3) ||
		    (ptr_bytes == 3 && (is_ptr_val(n->kids[0]) || is_ptr_val(n->kids[1])) &&
		     is_ptr_or_null_cnst(n->kids[0]) && is_ptr_or_null_cnst(n->kids[1])))
			return find_leftmost_slot(&n->kids[0], target, expr, has_call);
		if (n->syms[0] && ot != F && !is_i32_op(op) && g == EQ && is_int_zero(n->kids[0]))
			return find_leftmost_slot(&n->kids[1], target, expr, has_call);
		return find_leftmost_slot(&n->kids[0], target, expr, has_call);
	default:
		return NULL;
	}
}

static Code find_next_forest_code(Code cp) {
	Code p;
	for (p = cp->next; p; p = p->next) {
		if (p->kind == Defpoint || p->kind == Local)
			continue;
		if ((p->kind == Gen || p->kind == Jump) && p->u.forest == NULL)
			continue;
		if (p->kind == Gen || p->kind == Jump)
			return p;
		return NULL;
	}
	return NULL;
}

static Symbol label_root(Symbol s) {
	while (s && s->scope == LABELS && s->u.l.equatedto)
		s = s->u.l.equatedto;
	return s;
}

static int scalar_same_type(Symbol a, Symbol b) {
	int aop = ttob(unqual(a->type));
	int bop = ttob(unqual(b->type));
	return optype(aop) == optype(bop) && opsize(aop) == opsize(bop);
}

static int count_reads_of(Node n, Symbol t) {
	int g;
	if (!n) return 0;
	g = generic(n->op);
	if (g == INDIR && n->kids[0] && generic(n->kids[0]->op) == ADDRL &&
	    n->kids[0]->syms[0] == t)
		return 1;
	if (g == ASGN && optype(n->op) != B && n->kids[0] &&
	    generic(n->kids[0]->op) == ADDRL && n->kids[0]->syms[0] == t)
		return count_reads_of(n->kids[1], t);
	return count_reads_of(n->kids[0], t) + count_reads_of(n->kids[1], t);
}

static void replace_reads_of(Node n, Symbol t, int src_addr_op, Symbol s) {
	int g;
	if (!n) return;
	g = generic(n->op);
	if (g == INDIR && n->kids[0] && generic(n->kids[0]->op) == ADDRL &&
	    n->kids[0]->syms[0] == t) {
		n->kids[0]->op = src_addr_op;
		n->kids[0]->syms[0] = s;
		return;
	}
	if (g == ASGN && optype(n->op) != B && n->kids[0] &&
	    generic(n->kids[0]->op) == ADDRL && n->kids[0]->syms[0] == t) {
		replace_reads_of(n->kids[1], t, src_addr_op, s);
		return;
	}
	replace_reads_of(n->kids[0], t, src_addr_op, s);
	replace_reads_of(n->kids[1], t, src_addr_op, s);
}

static int node_writes_scalar(Node n, Symbol s) {
	if (!n) return 0;
	if (generic(n->op) == ASGN && optype(n->op) != B && n->kids[0] &&
	    (generic(n->kids[0]->op) == ADDRL || generic(n->kids[0]->op) == ADDRF)) {
		Symbol lhs = n->kids[0]->syms[0];
		if (lhs->x.eaddr == SCALAR_LOCAL && strcmp(lhs->x.name, s->x.name) == 0)
			return 1;
	}
	return node_writes_scalar(n->kids[0], s) || node_writes_scalar(n->kids[1], s);
}

static int find_label_pos(Symbol lbl, Code *c_out, Node *n_out) {
	Code c;
	for (c = codehead.next; c; c = c->next) {
		Node p;
		if (c->kind != Gen && c->kind != Jump && c->kind != Label)
			continue;
		for (p = c->u.forest; p; p = p->link) {
			if (generic(p->op) == LABEL && label_root(p->syms[0]) == lbl) {
				*c_out = c;
				*n_out = p;
				return 1;
			}
		}
	}
	return 0;
}

static int succ_reaches_label_empty(Code c, Node n, Symbol lq) {
	Code cur_c = c;
	Node cur_n = n->link;
	int hops = 0;
	while (hops++ < 8) {
		while (!cur_n) {
			cur_c = cur_c->next;
			if (!cur_c) return 0;
			if (cur_c->kind == Defpoint || cur_c->kind == Local) continue;
			if ((cur_c->kind == Gen || cur_c->kind == Jump || cur_c->kind == Label) &&
			    cur_c->u.forest == NULL) continue;
			if (cur_c->kind != Gen && cur_c->kind != Jump && cur_c->kind != Label)
				return 0;
			cur_n = cur_c->u.forest;
		}
		if (generic(cur_n->op) == LABEL) {
			if (label_root(cur_n->syms[0]) == lq)
				return 1;
			cur_n = cur_n->link;
			continue;
		}
		if (generic(cur_n->op) == JUMP && cur_n->kids[0] &&
		    generic(cur_n->kids[0]->op) == ADDRG) {
			Symbol tgt = label_root(cur_n->kids[0]->syms[0]);
			if (tgt == lq)
				return 1;
			if (!find_label_pos(tgt, &cur_c, &cur_n))
				return 0;
			cur_n = cur_n->link;
			continue;
		}
		return 0;
	}
	return 0;
}

static Symbol find_preceding_label(Code cp, Node q) {
	Node p;
	Code c;
	if (cp->u.forest != q) {
		Node prev = NULL;
		for (p = cp->u.forest; p && p != q; p = p->link)
			prev = p;
		if (prev && generic(prev->op) == LABEL)
			return label_root(prev->syms[0]);
		return NULL;
	}
	for (c = cp->prev; c && c != &codehead; c = c->prev) {
		if (c->kind == Defpoint || c->kind == Local)
			continue;
		if ((c->kind == Gen || c->kind == Jump || c->kind == Label) &&
		    c->u.forest == NULL)
			continue;
		if (c->kind == Gen || c->kind == Jump || c->kind == Label) {
			Node last = c->u.forest;
			while (last->link) last = last->link;
			if (generic(last->op) == LABEL)
				return label_root(last->syms[0]);
		}
		return NULL;
	}
	return NULL;
}

static int try_elim_scalar_copy(Code cp, Node *pp) {
	Node q = *pp;
	Node expr = q->kids[1];
	Symbol t = q->kids[0]->syms[0];
	Symbol s;
	int tidx = find_scalar_idx(t);
	int sidx, seen = 0, need;
	int src_addr_op;
	Code c;
	Node r;

	if (tidx < 0 || cur_scalar_writes[tidx] != 1 || cur_scalar_reads[tidx] < 1)
		return 0;
	if (!expr || generic(expr->op) != INDIR || !expr->kids[0])
		return 0;
	src_addr_op = expr->kids[0]->op;
	if (generic(src_addr_op) != ADDRL && generic(src_addr_op) != ADDRF)
		return 0;
	s = expr->kids[0]->syms[0];
	if (s->x.eaddr != SCALAR_LOCAL || s == t || strcmp(s->x.name, t->x.name) == 0)
		return 0;
	if (!scalar_same_type(t, s))
		return 0;

	need = cur_scalar_reads[tidx];
	c = cp;
	r = q->link;
	for (;;) {
		while (!r) {
			c = c->next;
			if (!c) goto done_scan;
			if (c->kind == Defpoint || c->kind == Local) continue;
			if ((c->kind == Gen || c->kind == Jump) && c->u.forest == NULL) continue;
			if (c->kind != Gen && c->kind != Jump) goto done_scan;
			r = c->u.forest;
		}
		if (generic(r->op) == LABEL)
			break;
		seen += count_reads_of(r, t);
		if (seen == need)
			break;
		if (node_writes_scalar(r, s) || is_branch_or_label(r) || generic(r->op) == RET)
			break;
		r = r->link;
	}
done_scan:
	if (seen != need)
		return 0;

	c = cp;
	r = q->link;
	seen = 0;
	for (;;) {
		while (!r) {
			c = c->next;
			if (c->kind == Defpoint || c->kind == Local) continue;
			if ((c->kind == Gen || c->kind == Jump) && c->u.forest == NULL) continue;
			r = c->u.forest;
		}
		{
			int k = count_reads_of(r, t);
			if (k > 0) {
				replace_reads_of(r, t, src_addr_op, s);
				seen += k;
			}
		}
		if (seen == need)
			break;
		r = r->link;
	}
	sidx = find_scalar_idx(s);
	if (sidx >= 0)
		cur_scalar_reads[sidx] += need - 1;
	cur_scalar_writes[tidx] = 0;
	cur_scalar_reads[tidx] = 0;
	*pp = q->link;
	return 1;
}

static int try_coalesce_join_copy(Code cp, Node *pp) {
	Node q = *pp;
	Node rhs = q->kids[1];
	Symbol dst, src, lq;
	int srcidx, dstidx, matched = 0;
	Code c;

	if (generic(q->op) != ASGN || optype(q->op) == B || !q->kids[0])
		return 0;
	if (generic(q->kids[0]->op) != ADDRL && generic(q->kids[0]->op) != ADDRF)
		return 0;
	dst = q->kids[0]->syms[0];
	if (dst->x.eaddr != SCALAR_LOCAL)
		return 0;
	if (!rhs || generic(rhs->op) != INDIR || !rhs->kids[0] ||
	    generic(rhs->kids[0]->op) != ADDRL)
		return 0;
	src = rhs->kids[0]->syms[0];
	srcidx = find_scalar_idx(src);
	if (srcidx < 0 || cur_scalar_reads[srcidx] != 1 || cur_scalar_writes[srcidx] < 1)
		return 0;
	if (src == dst || strcmp(src->x.name, dst->x.name) == 0)
		return 0;
	if (!scalar_same_type(src, dst))
		return 0;
	lq = find_preceding_label(cp, q);
	if (!lq)
		return 0;

	for (c = codehead.next; c; c = c->next) {
		Node n;
		if (c->kind != Gen && c->kind != Jump && c->kind != Label)
			continue;
		for (n = c->u.forest; n; n = n->link) {
			if (generic(n->op) == ASGN && optype(n->op) != B && n->kids[0] &&
			    generic(n->kids[0]->op) == ADDRL && n->kids[0]->syms[0] == src) {
				if (!succ_reaches_label_empty(c, n, lq))
					return 0;
				matched++;
			}
		}
	}
	if (matched != cur_scalar_writes[srcidx])
		return 0;

	for (c = codehead.next; c; c = c->next) {
		Node n;
		if (c->kind != Gen && c->kind != Jump && c->kind != Label)
			continue;
		for (n = c->u.forest; n; n = n->link) {
			if (generic(n->op) == ASGN && optype(n->op) != B && n->kids[0] &&
			    generic(n->kids[0]->op) == ADDRL && n->kids[0]->syms[0] == src) {
				n->kids[0]->op = q->kids[0]->op;
				n->kids[0]->syms[0] = dst;
			}
		}
	}
	dstidx = find_scalar_idx(dst);
	if (dstidx >= 0)
		cur_scalar_writes[dstidx] += cur_scalar_writes[srcidx] - 1;
	cur_scalar_writes[srcidx] = 0;
	cur_scalar_reads[srcidx] = 0;
	*pp = q->link;
	return 1;
}

static int node_refs_label(Node n, Symbol lbl) {
	int g;
	if (!n) return 0;
	g = generic(n->op);
	if (g == JUMP && n->kids[0] && generic(n->kids[0]->op) == ADDRG &&
	    label_root(n->kids[0]->syms[0]) == lbl)
		return 1;
	if ((g == EQ || g == NE || g == LT || g == LE || g == GT || g == GE) &&
	    n->syms[0] && label_root(n->syms[0]) == lbl)
		return 1;
	return 0;
}

static int count_label_refs(Symbol lbl) {
	Code cp;
	int cnt = 0;
	for (cp = codehead.next; cp; cp = cp->next) {
		if (cp->kind == Gen || cp->kind == Jump || cp->kind == Label) {
			Node p;
			for (p = cp->u.forest; p; p = p->link) {
				if (node_refs_label(p, lbl))
					cnt++;
			}
		} else if (cp->kind == Switch) {
			int i;
			if (cp->u.swtch.deflab && label_root(cp->u.swtch.deflab) == lbl)
				cnt++;
			for (i = 0; i < cp->u.swtch.size; i++) {
				if (cp->u.swtch.labels[i] && label_root(cp->u.swtch.labels[i]) == lbl)
					cnt++;
			}
		}
	}
	return cnt;
}

static int next_node_slot(Code c, Node *pp, Code *c_out, Node **pp_out) {
	Node q = *pp;
	if (q->link) {
		*c_out = c;
		*pp_out = &q->link;
		return 1;
	}
	for (c = c->next; c; c = c->next) {
		if (c->kind == Defpoint || c->kind == Local)
			continue;
		if ((c->kind == Gen || c->kind == Jump || c->kind == Label) &&
		    c->u.forest == NULL)
			continue;
		if (c->kind == Gen || c->kind == Jump || c->kind == Label) {
			*c_out = c;
			*pp_out = &c->u.forest;
			return 1;
		}
		return 0;
	}
	return 0;
}

static int asgn_const_01(Node n, Symbol *sym_out, int *val_out) {
	Node rhs;
	Symbol s;
	int sop, sot;
	if (!n || generic(n->op) != ASGN || optype(n->op) == B || !n->kids[0] ||
	    generic(n->kids[0]->op) != ADDRL)
		return 0;
	s = n->kids[0]->syms[0];
	if (find_scalar_idx(s) < 0)
		return 0;
	sop = ttob(unqual(s->type));
	sot = optype(sop);
	if ((sot != I && sot != U) || is_i32_op(sop))
		return 0;
	rhs = n->kids[1];
	if (!rhs || generic(rhs->op) != CNST)
		return 0;
	if (optype(rhs->op) == I) {
		long v = rhs->syms[0]->u.c.v.i;
		if (v != 0 && v != 1) return 0;
		*val_out = (int)v;
	} else if (optype(rhs->op) == U) {
		unsigned long v = rhs->syms[0]->u.c.v.u;
		if (v != 0 && v != 1) return 0;
		*val_out = (int)v;
	} else {
		return 0;
	}
	*sym_out = s;
	return 1;
}

static int invert_cmp_generic(int g) {
	switch (g) {
	case EQ: return NE;
	case NE: return EQ;
	case LT: return GE;
	case GE: return LT;
	case GT: return LE;
	case LE: return GT;
	default: return 0;
	}
}

static void optimize_fn_bool_diamonds(void) {
	Code c0;
	for (c0 = codehead.next; c0; c0 = c0->next) {
		Node *p0;
		if (c0->kind != Gen && c0->kind != Jump && c0->kind != Label)
			continue;
		p0 = &c0->u.forest;
		while (*p0) {
			Node n0 = *p0, n1, n2, n3, n4, n5;
			Code c1, c2, c3, c4, c5;
			Node *p1, *p2, *p3, *p4, *p5;
			Symbol l1, l2, s1, s2;
			int g0, ot0, v1, v2, new_g;

			g0 = generic(n0->op);
			if (!((g0 == EQ || g0 == NE || g0 == LT || g0 == LE || g0 == GT || g0 == GE) &&
			      n0->syms[0] != NULL)) {
				p0 = &n0->link;
				continue;
			}
			if (!next_node_slot(c0, p0, &c1, &p1) ||
			    !next_node_slot(c1, p1, &c2, &p2) ||
			    !next_node_slot(c2, p2, &c3, &p3) ||
			    !next_node_slot(c3, p3, &c4, &p4) ||
			    !next_node_slot(c4, p4, &c5, &p5)) {
				p0 = &n0->link;
				continue;
			}
			n1 = *p1; n2 = *p2; n3 = *p3; n4 = *p4; n5 = *p5;
			l1 = label_root(n0->syms[0]);
			if (!asgn_const_01(n1, &s1, &v1) ||
			    generic(n2->op) != JUMP || !n2->kids[0] ||
			    generic(n2->kids[0]->op) != ADDRG ||
			    generic(n3->op) != LABEL || label_root(n3->syms[0]) != l1 ||
			    !asgn_const_01(n4, &s2, &v2) || s2 != s1 || v2 != 1 - v1 ||
			    generic(n5->op) != LABEL) {
				p0 = &n0->link;
				continue;
			}
			l2 = label_root(n2->kids[0]->syms[0]);
			if (l2 == l1 || label_root(n5->syms[0]) != l2 || count_label_refs(l1) != 1) {
				p0 = &n0->link;
				continue;
			}
			ot0 = optype(n0->op);
			/* For floats, inverting ordered comparisons (LT/LE/GT/GE) breaks NaN semantics. */
			if (ot0 == F && v1 == 1 && g0 != EQ && g0 != NE) {
				p0 = &n0->link;
				continue;
			}
			new_g = (v1 == 1) ? invert_cmp_generic(g0) : g0;
			/* Unlink n5 (if only n2 referenced L2), n4, n3, n2 in strict reverse order,
			 * then detach n0 into n1->kids[1]. */
			if (count_label_refs(l2) == 1)
				*p5 = n5->link;
			*p4 = n4->link;
			*p3 = n3->link;
			*p2 = n2->link;
			*p0 = n0->link;
			n0->op = new_g + optype(n0->op) + sizeop(opsize(n0->op));
			n0->syms[0] = NULL;
			n0->link = NULL;
			n1->kids[1] = n0;
		}
	}
}

static void optimize_fn_temps(void) {
	Code cp;
	int i, changed;

	optimize_fn_bool_diamonds();

	for (i = 0; i < cur_scalar_cnt; i++) {
		cur_scalar_writes[i] = 0;
		cur_scalar_reads[i] = 0;
	}
	for (cp = codehead.next; cp; cp = cp->next) {
		if (cp->kind == Gen || cp->kind == Jump || cp->kind == Label) {
			Node p;
			for (p = cp->u.forest; p; p = p->link)
				count_scalar_rw(p);
		}
	}

	do {
		changed = 0;
		for (cp = codehead.next; cp; cp = cp->next) {
			Node *pp;
			if (cp->kind != Gen && cp->kind != Jump && cp->kind != Label)
				continue;
			pp = &cp->u.forest;
			while (*pp) {
				Node q = *pp;
				Node expr, next, *slot;
				Code cp2 = NULL;
				Symbol t;
				int tidx, sop, sot, sos, has_call;

				if (try_coalesce_join_copy(cp, pp)) {
					changed = 1;
					continue;
				}
				if (generic(q->op) != ASGN || optype(q->op) == B ||
				    !q->kids[0] || generic(q->kids[0]->op) != ADDRL) {
					pp = &q->link;
					continue;
				}
				if (try_elim_scalar_copy(cp, pp)) {
					changed = 1;
					continue;
				}
				t = q->kids[0]->syms[0];
				tidx = find_scalar_idx(t);
				if (tidx < 0 || cur_scalar_writes[tidx] != 1 || cur_scalar_reads[tidx] != 1) {
					pp = &q->link;
					continue;
				}
				expr = q->kids[1];
				sop = ttob(unqual(t->type));
				sot = optype(sop);
				sos = opsize(sop);
				if ((sot == I || sot == U) && sos < word_bytes &&
				    !rhs_already_narrowed(expr, sot, sos)) {
					pp = &q->link;
					continue;
				}
				has_call = node_has_call(expr);
				if (q->link) {
					next = q->link;
				} else {
					cp2 = find_next_forest_code(cp);
					next = cp2 ? cp2->u.forest : NULL;
				}
				if (!next || generic(next->op) == LABEL) {
					pp = &q->link;
					continue;
				}
				if (has_call && (generic(next->op) == ARG || node_has_call(next))) {
					pp = &q->link;
					continue;
				}
				slot = find_leftmost_slot(&next, t, expr, has_call);
				if (!slot || slot == &next || !*slot ||
				    (is_val_cmp(expr) ? word_bytes : opsize(expr->op)) != opsize((*slot)->op) ||
				    (is_val_cmp(expr) ? I : optype(expr->op)) != optype((*slot)->op)) {
					pp = &q->link;
					continue;
				}
				*slot = expr;
				cur_scalar_writes[tidx] = 0;
				cur_scalar_reads[tidx] = 0;
				if (!cp2) {
					*pp = q->link;
				} else if (has_call) {
					cp2->u.forest = next->link;
					next->link = NULL;
					*pp = next;
				} else {
					*pp = NULL;
				}
				changed = 1;
			}
		}
	} while (changed);
}

static int label_is_referenced(Symbol lbl) {
	return count_label_refs(lbl) > 0;
}

/* Strip unreachable JUMPs after RET/JUMP and unreferenced trailing exit labels.
 * Returns 1 if control cannot fall off the end of the function. */
static int optimize_fn_tail(void) {
	Code cp;
	int dead = 0;

	/* 1. Drop dead JUMP immediately following RET or JUMP (before next LABEL). */
	for (cp = codehead.next; cp; cp = cp->next) {
		Node *pp;
		if (cp->kind != Gen && cp->kind != Jump && cp->kind != Label)
			continue;
		pp = &cp->u.forest;
		while (*pp) {
			Node q = *pp;
			int g = generic(q->op);
			if (g == LABEL) {
				dead = 0;
				pp = &q->link;
			} else if (dead && g == JUMP) {
				*pp = q->link;
			} else {
				if (g == RET || g == JUMP)
					dead = 1;
				pp = &q->link;
			}
		}
	}

	/* 2. Drop unreferenced trailing exit LABEL(s). */
	for (;;) {
		Node *last_pp = NULL;
		for (cp = codehead.next; cp; cp = cp->next) {
			Node *pp;
			if (cp->kind != Gen && cp->kind != Jump && cp->kind != Label)
				continue;
			for (pp = &cp->u.forest; *pp; pp = &(*pp)->link)
				last_pp = pp;
		}
		if (last_pp && *last_pp && generic((*last_pp)->op) == LABEL &&
		    !label_is_referenced(label_root((*last_pp)->syms[0]))) {
			*last_pp = NULL;
			continue;
		}
		if (last_pp && *last_pp) {
			int g = generic((*last_pp)->op);
			return (g == RET || g == JUMP);
		}
		return 0;
	}
}

static void I(emit)(Node p) {
	for (; p; p = p->link) {
		ir4_printf(" ");
		emit_node(p);
		if (generic(p->op) == CALL && optype(p->op) != V) {
			ir4_printf(" drop");
		}
		ir4_printf("\n");
	}
}

static void I(export)(Symbol p) {
	(void)p;
}

static void I(function)(Symbol f, Symbol caller[], Symbol callee[], int ncalls) {
	int i;
	Type rty = freturn(f->type);
	int ret_void = (rty == voidtype || isstruct(rty));
	int is_va = variadic(f->type);
	int total_locals;
	int ends_unreach = 0;

	(void)ncalls;
	close_global();
	(*IR->segment)(CODE);

	offset = 0;
	cur_scalar_cnt = 0;
	cur_param_cnt = 0;
	cur_fn_is_va = is_va;
	cur_fn_oldstyle = (f->type && isfunc(f->type)) ? f->type->u.f.oldstyle : 0;
	for (i = 0; caller[i] && callee[i]; i++) {
		cur_param_cnt = i + 1;
		if (param_types_compat(caller[i]->type, callee[i]->type) &&
		    !caller[i]->addressed && !callee[i]->addressed &&
		    cur_param_cnt <= MAX_SCALAR_LOCALS) {
			caller[i]->x.eaddr = callee[i]->x.eaddr = SCALAR_LOCAL;
			caller[i]->x.offset = callee[i]->x.offset = 0;
			caller[i]->x.name = callee[i]->x.name = stringf("p%d", i);
		} else {
			int sz = caller[i]->type->size;
			int al = caller[i]->type->align;
			if (al < 1) al = 1;
			offset = roundup(offset, al);
			caller[i]->x.eaddr = callee[i]->x.eaddr = SCALAR_NONE;
			caller[i]->x.offset = callee[i]->x.offset = offset;
			caller[i]->x.name = callee[i]->x.name = stringf("%d", offset);
			offset += sz;
		}
	}
	maxoffset = offset;
	cur_fn_spill_max = 0;
	gen_spill_pos = 0;
	gencode(caller, callee);

	if (offset > maxoffset)
		maxoffset = offset;
	for (i = 0; caller[i] && callee[i]; i++) {
		if (caller[i]->x.eaddr == SCALAR_DEMOTED || callee[i]->x.eaddr == SCALAR_DEMOTED) {
			int sz = caller[i]->type->size;
			int al = caller[i]->type->align;
			if (al < 1) al = 1;
			maxoffset = roundup(maxoffset, al);
			caller[i]->x.eaddr = callee[i]->x.eaddr = SCALAR_NONE;
			caller[i]->x.offset = callee[i]->x.offset = maxoffset;
			caller[i]->x.name = callee[i]->x.name = stringf("%d", maxoffset);
			maxoffset += sz;
		}
	}
	for (i = 0; i < cur_scalar_cnt; i++) {
		Symbol s = cur_scalars[i];
		if (s->x.eaddr == SCALAR_DEMOTED) {
			int al = s->type->align;
			if (al < 1) al = 1;
			maxoffset = roundup(maxoffset, al);
			s->x.eaddr = SCALAR_NONE;
			s->x.offset = maxoffset;
			s->x.name = stringf("%d", maxoffset);
			maxoffset += s->type->size;
		}
	}
	if (cur_fn_spill_max > 0) {
		int al = IR->intmetric.align > 1 ? IR->intmetric.align : 1;
		maxoffset = roundup(maxoffset, al);
		cur_fn_spill_base = maxoffset;
		maxoffset += cur_fn_spill_max;
	} else {
		cur_fn_spill_base = maxoffset;
	}
	cur_fn_va_base = maxoffset;
	cur_fn_va_max = 0;
	icall_arg_cnt = 0;
	icall_spill_cnt = 0;
	icall_spill_pos = 0;

	optimize_fn_temps();
	ends_unreach = optimize_fn_tail();

	fn_buf.len = 0;
	if (fn_buf.data) fn_buf.data[0] = '\0';
	cur_buf = &fn_buf;
	emitcode();
	cur_buf = &code_buf;

	total_locals = maxoffset + cur_fn_va_max;
	{
		char sig[1024];
		int seen = 0;
		format_fn_sig(sig, f, caller, NULL, is_va, rty);
		for (i = 0; i < fwd_emitted_cnt; i++) {
			if (fwd_emitted[i] == f) {
				seen = 1;
				break;
			}
		}
		if (!seen) {
			if (fwd_emitted_cnt < 256)
				fwd_emitted[fwd_emitted_cnt++] = f;
			sb_printf(&fwd_buf, "fwd %s\n", sig);
		}
		sb_printf(&code_buf, "\nfn %s\n", sig);
	}
	for (i = 0; i < cur_scalar_cnt; i++) {
		Symbol s = cur_scalars[i];
		if (s->x.eaddr == SCALAR_LOCAL &&
		    (cur_scalar_writes[i] > 0 || cur_scalar_reads[i] > 0))
			sb_printf(&code_buf, "  var %s %s\n", s->x.name, ir4_type_str(s->type));
	}
	if (total_locals > 0) {
		sb_printf(&code_buf, "  var _locals :bytes %d\n", total_locals);
	}
	for (i = 0; caller[i] && callee[i]; i++) {
		if (callee[i]->x.eaddr == SCALAR_NONE) {
			int op = ttob(caller[i]->type);
			int off = callee[i]->x.offset;
			if (off == 0)
				sb_printf(&code_buf, "  p%d _locals %s\n", i, ir4_store_op(op));
			else
				sb_printf(&code_buf, "  p%d _locals %d a+ %s\n", i, off, ir4_store_op(op));
		}
	}
	if (fn_buf.data && fn_buf.len > 0) {
		sb_append(&code_buf, fn_buf.data);
	}
	if (!ret_void && !ends_unreach) {
		const char *rt = ir4_type_str(rty);
		if (strcmp(rt, ":f") == 0) sb_printf(&code_buf, "  0.0\n");
		else if (strcmp(rt, ":a") == 0) sb_printf(&code_buf, "  $0:a\n");
		else if (strcmp(rt, ":i32") == 0) sb_printf(&code_buf, "  0:i32\n");
		else sb_printf(&code_buf, "  0\n");
	}
	sb_printf(&code_buf, "end\n");
	cur_fn_is_va = 0;
	cur_fn_oldstyle = 0;
}

static Node I(gen)(Node p) {
	Node q;
	for (q = p; q; q = q->link) {
		check_scalar_uses(q);
		if (generic(q->op) == ARG) {
			if (!has_call_before_branch(q)) {
				const char *t, *ld, *st;
				int sz, al;
				arg_stack_info(q, &t, &ld, &st, &sz, &al);
				gen_spill_pos = roundup(gen_spill_pos, al) + sz;
				if (gen_spill_pos > cur_fn_spill_max)
					cur_fn_spill_max = gen_spill_pos;
			} else {
				gen_spill_pos = 0;
			}
		} else if (node_has_call(q)) {
			gen_spill_pos = 0;
		}
	}
	return p;
}

static void I(global)(Symbol p) {
	close_global();
	cur_global = p;
}

static void I(import)(Symbol p) {
	if (p && isfunc(p->type) && p->ref > 0)
		emit_fwd_for(p);
}

static void I(local)(Symbol p) {
	if (!p->addressed && p->sclass != STATIC && is_native_scalar(p->type) &&
	    cur_param_cnt + cur_scalar_cnt < MAX_SCALAR_LOCALS) {
		p->x.eaddr = SCALAR_LOCAL;
		p->x.offset = 0;
		p->x.name = stringf("l%d", cur_scalar_cnt);
		cur_scalars[cur_scalar_cnt++] = p;
		return;
	}
	{
		int al = p->type->align;
		if (al < 1) al = 1;
		offset = roundup(offset, al);
		p->x.name = stringf("%d", offset);
		p->x.eaddr = SCALAR_NONE;
		p->x.offset = offset;
		offset += p->type->size;
	}
}

static void I(progbeg)(int argc, char *argv[]) {
	extern float density;
	int i;
	density = 2.0f;
	for (i = 0; i < argc; i++) {
		if (strncmp(argv[i], "-prefix=", 8) == 0) {
			tu_prefix = argv[i] + 8;
		}
	}
	word_bytes = IR->intmetric.size;
	ptr_bytes = IR->ptrmetric.size;
	if (!prog_started) {
		prog_started = 1;
		print("require \"c.ir4\"\n");
		if (word_bytes == 2 && ptr_bytes == 3) {
			print("require \"libc16x24.ir4\"\n");
		} else {
			print("require \"libc%d.ir4\"\n", word_bytes * 8);
		}
	}
}

static void I(progend)(void) {
	close_global();
	sb_flush(&fwd_buf);
	sb_flush(&lit_buf);
	sb_flush(&bss_buf);
	sb_flush(&data_buf);
	sb_flush(&code_buf);
	free(fn_buf.data);
	fn_buf.data = NULL;
	fn_buf.len = fn_buf.cap = 0;
}

static void I(space)(int n) {
	StrBuf *sb = seg_buf();
	if (cur_global && !in_data_block && cur_seg == BSS) {
		sb_printf(&bss_buf, "var %s :bytes %d\n", ir4_symname(cur_global), n);
		cur_global = NULL;
	} else {
		int i;
		ensure_data_block();
		for (i = 0; i < n; i++) {
			sb_append(sb, "  0:i8\n");
		}
	}
}

static void I(stabline)(Coordinate *cp) {
	static char *prevfile;
	static int prevline;

	if (cp->file && (prevfile == NULL || strcmp(prevfile, cp->file) != 0)) {
		prevfile = cp->file;
		prevline = 0;
	}
	if (cp->y != prevline && cp->file) {
		prevline = cp->y;
		sb_printf(cur_buf, "#line %d \"%s\"\n", cp->y, cp->file);
	}
}

#define ir4_blockbeg blockbeg
#define ir4_blockend blockend

Interface ir4_16IR = {
	1, 1, 0,	/* char */
	2, 1, 0,	/* short */
	2, 1, 0,	/* int */
	4, 1, 0,	/* long */
	4, 1, 0,	/* long long */
	4, 1, 0,	/* float */
	4, 1, 0,	/* double */
	4, 1, 0,	/* long double */
	2, 1, 0,	/* T* */
	0, 1, 0,	/* struct */
	1,		/* little_endian */
	0,		/* mulops_calls */
	0,		/* wants_callb */
	0,		/* wants_argb */
	1,		/* left_to_right */
	0,		/* wants_dag */
	0,		/* unsigned_char */
	I(address),
	I(blockbeg),
	I(blockend),
	I(defaddress),
	I(defconst),
	I(defstring),
	I(defsymbol),
	I(emit),
	I(export),
	I(function),
	I(gen),
	I(global),
	I(import),
	I(local),
	I(progbeg),
	I(progend),
	I(segment),
	I(space),
	0,		/* stabblock */
	0,		/* stabend */
	0,		/* stabfend */
	0,		/* stabinit */
	I(stabline),
	0,		/* stabsym */
	0,		/* stabtype */
};

Interface ir4_16x24IR = {
	1, 1, 0,	/* char */
	2, 1, 0,	/* short */
	2, 1, 0,	/* int */
	4, 1, 0,	/* long */
	4, 1, 0,	/* long long */
	4, 1, 0,	/* float */
	4, 1, 0,	/* double */
	4, 1, 0,	/* long double */
	3, 1, 0,	/* T* */
	0, 1, 0,	/* struct */
	1,		/* little_endian */
	0,		/* mulops_calls */
	0,		/* wants_callb */
	0,		/* wants_argb */
	1,		/* left_to_right */
	0,		/* wants_dag */
	0,		/* unsigned_char */
	I(address),
	I(blockbeg),
	I(blockend),
	I(defaddress),
	I(defconst),
	I(defstring),
	I(defsymbol),
	I(emit),
	I(export),
	I(function),
	I(gen),
	I(global),
	I(import),
	I(local),
	I(progbeg),
	I(progend),
	I(segment),
	I(space),
	0,		/* stabblock */
	0,		/* stabend */
	0,		/* stabfend */
	0,		/* stabinit */
	I(stabline),
	0,		/* stabsym */
	0,		/* stabtype */
};

Interface ir4_32IR = {
	1, 1, 0,	/* char */
	2, 2, 0,	/* short */
	4, 4, 0,	/* int */
	4, 4, 0,	/* long */
	4, 4, 0,	/* long long */
	4, 4, 0,	/* float */
	4, 4, 0,	/* double */
	4, 4, 0,	/* long double */
	4, 4, 0,	/* T* */
	0, 4, 0,	/* struct */
	1,		/* little_endian */
	0,		/* mulops_calls */
	0,		/* wants_callb */
	0,		/* wants_argb */
	1,		/* left_to_right */
	0,		/* wants_dag */
	0,		/* unsigned_char */
	I(address),
	I(blockbeg),
	I(blockend),
	I(defaddress),
	I(defconst),
	I(defstring),
	I(defsymbol),
	I(emit),
	I(export),
	I(function),
	I(gen),
	I(global),
	I(import),
	I(local),
	I(progbeg),
	I(progend),
	I(segment),
	I(space),
	0,		/* stabblock */
	0,		/* stabend */
	0,		/* stabfend */
	0,		/* stabinit */
	I(stabline),
	0,		/* stabsym */
	0,		/* stabtype */
};

Interface ir4_64IR = {
	1, 1, 0,	/* char */
	2, 2, 0,	/* short */
	8, 8, 0,	/* int */
	8, 8, 0,	/* long */
	8, 8, 0,	/* long long */
	8, 8, 0,	/* float */
	8, 8, 0,	/* double */
	8, 8, 0,	/* long double */
	8, 8, 0,	/* T* */
	0, 8, 0,	/* struct */
	1,		/* little_endian */
	0,		/* mulops_calls */
	0,		/* wants_callb */
	0,		/* wants_argb */
	1,		/* left_to_right */
	0,		/* wants_dag */
	0,		/* unsigned_char */
	I(address),
	I(blockbeg),
	I(blockend),
	I(defaddress),
	I(defconst),
	I(defstring),
	I(defsymbol),
	I(emit),
	I(export),
	I(function),
	I(gen),
	I(global),
	I(import),
	I(local),
	I(progbeg),
	I(progend),
	I(segment),
	I(space),
	0,		/* stabblock */
	0,		/* stabend */
	0,		/* stabfend */
	0,		/* stabinit */
	I(stabline),
	0,		/* stabsym */
	0,		/* stabtype */
};
