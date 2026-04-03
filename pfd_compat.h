/*
 * pfd_compat.h - Compatibility layer for PostgreSQL-compatible distributions
 *
 * Provides unified macros for heap tuple xmin/xmax access and
 * FullTransactionId epoch extraction across standard PostgreSQL
 * and distributions with modified tuple access APIs (e.g. DoubleXmax).
 *
 * Detection is compile-time via preprocessor feature checks —
 * no distribution-specific conditionals.
 */

#ifndef PFD_COMPAT_H
#define PFD_COMPAT_H

#include "postgres.h"
#include "access/htup_details.h"

/*
 * Heap tuple xmin/xmax access compatibility.
 *
 * Standard PostgreSQL provides HeapTupleHeaderGetXmin/GetRawXmax that take
 * a single HeapTupleHeader argument — as a macro (PG < 18) or an inline
 * function (PG 18+).
 *
 * Some distributions replace these with page-aware accessors that require
 * additional context (Page and toast flag). We detect this at compile time:
 * if HeapTupleHeaderGetXmin is not a preprocessor macro AND we are on
 * PG < 18, we assume page-aware wrappers are needed.
 */
#if defined(HeapTupleHeaderGetXmin) || PG_VERSION_NUM >= 180000
/*
 * Standard PostgreSQL path:
 *   PG < 18  — HeapTupleHeaderGetXmin is a macro
 *   PG 18+   — HeapTupleHeaderGetXmin is an inline function (single arg)
 */
#define PFD_HeapTupleHeaderGetXmin(page, htup, is_toast) \
	HeapTupleHeaderGetXmin(htup)
#define PFD_HeapTupleHeaderGetRawXmax(page, htup, is_toast) \
	HeapTupleHeaderGetRawXmax(htup)

#else
/*
 * HeapTupleHeaderGetXmin is not a macro and PG < 18.
 * This indicates a distribution with page-aware xmin/xmax access
 * (e.g. DoubleXmax support). Provide wrappers using the page-context API.
 */
static inline TransactionId
pfd_HeapTupleHeaderGetXmin(Page page, HeapTupleHeader htup, bool is_toast)
{
	HeapTupleData tuple = {0};

	if (HeapPageIsDoubleXmax(page))
		return FrozenTransactionId;

	tuple.t_data = htup;
	HeapTupleCopyXminFromPage(&tuple, page, is_toast);
	return HeapTupleGetXmin(&tuple);
}

static inline TransactionId
pfd_HeapTupleHeaderGetRawXmax(Page page, HeapTupleHeader htup, bool is_toast)
{
	HeapTupleData tuple = {0};

	if (HeapPageIsDoubleXmax(page))
		return HeapTupleHeaderGetDoubleXmax(htup);

	tuple.t_data = htup;
	HeapTupleCopyXmaxFromPage(&tuple, page, is_toast);
	return tuple.t_xmax;
}

#define PFD_HeapTupleHeaderGetXmin(page, htup, is_toast) \
	pfd_HeapTupleHeaderGetXmin((page), (htup), (is_toast))
#define PFD_HeapTupleHeaderGetRawXmax(page, htup, is_toast) \
	pfd_HeapTupleHeaderGetRawXmax((page), (htup), (is_toast))

#endif /* HeapTupleHeaderGetXmin / PG_VERSION_NUM */

/*
 * FullTransactionId epoch extraction compatibility.
 *
 * EpochFromFullTransactionId is a standard macro since PostgreSQL 12.
 * Provide a fallback for distributions that reorganize the transaction API.
 */
#ifdef EpochFromFullTransactionId
#define PFD_EpochFromFullTransactionId(xid) \
	EpochFromFullTransactionId(xid)
#else
#define PFD_EpochFromFullTransactionId(xid) \
	((uint32) (U64FromFullTransactionId(xid) >> 32))
#endif

#endif /* PFD_COMPAT_H */
