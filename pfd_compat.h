/*
 * pfd_compat.h - Compatibility layer for PostgreSQL-compatible distributions
 *
 * Provides unified macros for heap tuple xmin/xmax access and
 * FullTransactionId output across standard PostgreSQL and distributions
 * with 64-bit transaction IDs.
 *
 * Detection is compile-time via preprocessor feature checks -
 * no distribution-specific conditionals.
 */

#ifndef PFD_COMPAT_H
#define PFD_COMPAT_H

#include "postgres.h"
#include "access/htup_details.h"
#include "storage/bufpage.h"

/*
 * Heap tuple xmin/xmax access compatibility.
 *
 * Standard PostgreSQL stores 32-bit xids in the tuple header and provides
 * HeapTupleHeaderGetXmin/GetRawXmax that take a single HeapTupleHeader
 * argument - as a macro (PG < 18) or an inline function (PG 18+).
 *
 * Distributions with 64-bit xids define MaxShortTransactionId.  The tuple
 * header holds 32-bit short xids, and the page special area holds the 64-bit
 * bases: HeapPageSpecialData on heap pages, ToastPageSpecialData on toast
 * pages.  A page in "double xmax" format (pd_special == BLCKSZ, left by
 * pg_upgrade) has no special area: xmin is frozen and t_xmin/t_xmax hold the
 * high and low halves of a 64-bit xmax.
 *
 * The server-side accessors of these distributions change signatures between
 * major versions and elog(PANIC) on an unexpected pd_special, which a
 * frontend program can neither link nor afford on a damaged page.  So the
 * xids are decoded here from the page layout, and the page kind is taken
 * from pd_special.  A page whose pd_special matches neither layout gets
 * base 0, i.e. its short xids are shown as stored.
 */
#ifndef MaxShortTransactionId

#define PFD_HeapTupleHeaderGetXmin(page, htup) \
	HeapTupleHeaderGetXmin(htup)
#define PFD_HeapTupleHeaderGetRawXmax(page, htup) \
	HeapTupleHeaderGetRawXmax(htup)

#else

static inline void
pfd_PageGetXidBases(Page page, TransactionId *xid_base,
					TransactionId *multi_base)
{
	LocationIndex special = ((PageHeader) page)->pd_special;

	*xid_base = 0;
	*multi_base = 0;

	if (special == BLCKSZ - MAXALIGN(sizeof(HeapPageSpecialData)))
	{
		HeapPageSpecial heap_special =
			(HeapPageSpecial) ((char *) page + special);

		*xid_base = heap_special->pd_xid_base;
		*multi_base = heap_special->pd_multi_base;
	}
	else if (special == BLCKSZ - MAXALIGN(sizeof(ToastPageSpecialData)))
		*xid_base = ((ToastPageSpecial) ((char *) page + special))->pd_xid_base;
}

static inline TransactionId
pfd_ShortXidToFull(TransactionId base, ShortTransactionId xid)
{
	return TransactionIdIsNormal(xid) ? base + xid : (TransactionId) xid;
}

static inline TransactionId
pfd_HeapTupleHeaderGetXmin(Page page, HeapTupleHeader htup)
{
	TransactionId xid_base;
	TransactionId multi_base;

	if (HeapPageIsDoubleXmax(page) || HeapTupleHeaderXminFrozen(htup))
		return FrozenTransactionId;

	pfd_PageGetXidBases(page, &xid_base, &multi_base);
	return pfd_ShortXidToFull(xid_base, htup->t_choice.t_heap.t_xmin);
}

static inline TransactionId
pfd_HeapTupleHeaderGetRawXmax(Page page, HeapTupleHeader htup)
{
	TransactionId xid_base;
	TransactionId multi_base;

	if (HeapPageIsDoubleXmax(page))
		return HeapTupleHeaderGetDoubleXmax(htup);

	pfd_PageGetXidBases(page, &xid_base, &multi_base);
	return pfd_ShortXidToFull((htup->t_infomask & HEAP_XMAX_IS_MULTI) ?
							  multi_base : xid_base,
							  htup->t_choice.t_heap.t_xmax);
}

#define PFD_HeapTupleHeaderGetXmin(page, htup) \
	pfd_HeapTupleHeaderGetXmin((page), (htup))
#define PFD_HeapTupleHeaderGetRawXmax(page, htup) \
	pfd_HeapTupleHeaderGetRawXmax((page), (htup))

#endif /* MaxShortTransactionId */

/*
 * FullTransactionId output compatibility (PostgreSQL 12+).
 *
 * Standard PostgreSQL shows a FullTransactionId as epoch/xid, both 32-bit.
 * Distributions with 64-bit xids have no epoch (EpochFromFullTransactionId
 * is not defined) and their XidFromFullTransactionId returns the whole
 * 64-bit value, so it is shown as a single number, like their own tools do.
 */
#ifdef EpochFromFullTransactionId
#define PFD_FULL_XID_FORMAT "%u/%u"
#define PFD_FULL_XID_ARGS(fxid) \
	EpochFromFullTransactionId(fxid), XidFromFullTransactionId(fxid)
#else
#define PFD_FULL_XID_FORMAT UINT64_FORMAT
#define PFD_FULL_XID_ARGS(fxid) \
	(uint64) U64FromFullTransactionId(fxid)
#endif

#endif /* PFD_COMPAT_H */
