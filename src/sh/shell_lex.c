/*
        The shell lexer's assembly primitives as C sees them: the token
        layout, the operator numbering, the checks that hold both to
        src/sh/lex.c, and the prototypes of the ten routines in
        shell_lex.asm.c, which this file includes where they are emitted.

        STB-style: include for declarations; define SH_SHELL_LEX_IMPLEMENTATION
        in one translation unit to emit the assembly routines.
*/
#ifndef MOONWATER_SH_SHELL_LEX_H
#define MOONWATER_SH_SHELL_LEX_H

#if defined(__UINT32_TYPE__) && defined(__INT32_TYPE__) && defined(__UINT64_TYPE__)
typedef __UINT32_TYPE__ sh_u32;
typedef __INT32_TYPE__  sh_i32;
typedef __UINT64_TYPE__ sh_u64;
#else
#include <stdint.h>
typedef uint32_t sh_u32;
typedef int32_t  sh_i32;
typedef uint64_t sh_u64;
#endif

#define SH_LEX_END       0u
#define SH_LEX_WORD      1u
#define SH_LEX_OPERATOR  2u

/* Exact Moonwater OP_* numbering (longest-match first) */
#define SH_OP_AND_IF     1u  /* &&  */
#define SH_OP_OR_IF      2u  /* ||  */
#define SH_OP_DSEMI      3u  /* ;;  */
#define SH_OP_DLESS      4u  /* <<  */
#define SH_OP_DGREAT     5u  /* >>  */
#define SH_OP_LESSAND    6u  /* <&  */
#define SH_OP_GREATAND   7u  /* >&  */
#define SH_OP_LESSGREAT  8u  /* <>  */
#define SH_OP_CLOBBER    9u  /* >|  */
#define SH_OP_SEMI       10u /* ;   */
#define SH_OP_PIPE       11u /* |   */
#define SH_OP_AMP        12u /* &   */
#define SH_OP_LESS       13u /* <   */
#define SH_OP_GREAT      14u /* >   */
#define SH_OP_LPAREN     15u /* (   */
#define SH_OP_RPAREN     16u /* )   */
#define SH_OP_ANDGREAT   17u /* &>  */
#define SH_OP_ANDDGREAT  18u /* &>> */
#define SH_OP_HERESTRING 19u /* <<< */
#define SH_OP_PIPEAND    20u /* |&  */
#define SH_OP_SEMIAND    21u /* ;&  */
#define SH_OP_DSEMIAND   22u /* ;;& */

/* 32 bytes — byte-for-byte identical to Moonwater's lex_token */
struct sh_token {
        sh_u32      kind;   /* +0  SH_LEX_WORD / SH_LEX_OPERATOR */
        sh_u32      op;     /* +4  SH_OP_* (0 for words) */
        const char *text;   /* +8  borrowed pointer into src */
        sh_u64      length; /* +16 byte length */
        sh_u64      at;     /* +24 byte offset from src start */
};

#ifdef offset_of
#define SH_LEX_OFFSET(T, M) offset_of(T, M)
#else
#define SH_LEX_OFFSET(T, M) ((sh_u64)&(((T *)0)->M))
#endif

_Static_assert(sizeof(struct sh_token) == 32, "sh_token must be 32 bytes");
_Static_assert(SH_LEX_OFFSET(struct sh_token, kind)   == 0,  "sh_token.kind offset");
_Static_assert(SH_LEX_OFFSET(struct sh_token, op)     == 4,  "sh_token.op offset");
_Static_assert(SH_LEX_OFFSET(struct sh_token, text)   == 8,  "sh_token.text offset");
_Static_assert(SH_LEX_OFFSET(struct sh_token, length) == 16, "sh_token.length offset");
_Static_assert(SH_LEX_OFFSET(struct sh_token, at)     == 24, "sh_token.at offset");

/* When included alongside src/sh/lex.c, prove 1:1 ABI parity with lex_token & OP_* */
#if defined(LEX_WORD) && defined(OP_DSEMIAND)
_Static_assert(sizeof(struct sh_token) == sizeof(lex_token), "sh_token != lex_token size");
_Static_assert(SH_LEX_END == LEX_END && SH_LEX_WORD == LEX_WORD && SH_LEX_OPERATOR == LEX_OPERATOR,
               "SH_LEX_* mismatch");
_Static_assert(SH_OP_AND_IF == OP_AND_IF && SH_OP_DSEMIAND == OP_DSEMIAND &&
               SH_OP_HERESTRING == OP_HERESTRING && SH_OP_PIPEAND == OP_PIPEAND,
               "SH_OP_* mismatch");
#endif

sh_i32      sh_lex_line(const char *src, sh_u64 len, struct sh_token *out, sh_u32 cap);
sh_u64      sh_unquote(const char *src, sh_u64 len, char *dst, sh_u64 dst_cap);
sh_i32      sh_valid_name(const char *name, sh_u64 len);
sh_i32      sh_param_name(const char *name, sh_u64 len);
const char *sh_escaped_end(const char *at, sh_u32 quote);
sh_i32      sh_assign_split(const char *word, sh_u64 len, sh_u64 *name_len_out);
sh_i32      sh_param_pattern(const char *at);
sh_i32      sh_dless_candidate(const char *line, const char *at);
sh_i32      sh_word_is(const char *at, const char *word, sh_u64 length);
sh_i32      sh_assign_head(const char *text, sh_u64 length);

#endif /* MOONWATER_SH_SHELL_LEX_H */

#ifdef SH_SHELL_LEX_IMPLEMENTATION
#include "shell_lex.asm.c"
#endif /* SH_SHELL_LEX_IMPLEMENTATION */
