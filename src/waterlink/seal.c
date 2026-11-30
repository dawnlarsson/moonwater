/*
        Sealing and opening a waterlink datagram, over lib.c's assembly.

        AES-128-GCM, shaped to the datagram rather than to a general record.
        Because the datagram is whole blocks and the cleartext header is
        exactly one of them (waterlink.c says why), the header, box and tag
        sit at fixed offsets and the whole operation is one assembly body
        around two calls into lib.c: aes128_ctr_blocks once, ghash_blocks
        once. A datagram of
        acknowledgements alone is the same shape cut shorter. The general path in
        net.c pays for an arbitrary record -- a separate call for the tag's
        block, padding for partial blocks, and a framing layer around both --
        and a datagram needs none of it.

        The one trick is the tag's mask. GCM encrypts counter one for the tag
        and counters two onward for the text, which is one counter-mode run
        starting at one if the block in front of the text is zero. The header
        is that block: it is set aside, the slot is zeroed, seventy four
        blocks go through in a single call, and the first block out is the
        mask. Then the header comes back and is hashed as what it always was,
        the associated data.

        This is included where lib.c and net.c's crypto are already in scope;
        the prepared key is net.c's crypto_aesgcm_key.

        Dawn Larsson - Apache-2.0 license
        github.com/dawnlarsson/moonwater
*/

#ifndef WATERLINK_SEAL_INCLUDED
#define WATERLINK_SEAL_INCLUDED

#include "waterlink.c"

/*
        The two bodies, one per machine, each around one call to
        aes128_ctr_blocks and one to ghash_blocks.

        Sealing: the box is zeroed from used to its end, and the counter
        runs over header and box from J0 -- the nonce is the header's
        counter, little endian, behind four zero bytes (WireGuard's layout;
        each direction of a session has its own key, so two ends counting up
        from one never use a nonce twice under one key), then GCM's block
        counter at one. The first block's key stream is the tag's mask; the
        header goes back, GCM's lengths block sits where the tag goes (the
        header is 128 bits of associated data, the box is the text), and
        header, box and lengths
        are hashed in one run -- one reduction of the state instead of two,
        which is the part of hashing a datagram nothing runs beside. The tag
        is the hash xored with the mask.

        Opening: the tag that arrived is kept, the lengths block borrows its
        slot, the hash is taken over the ciphertext and the slot given back;
        then the counter run decrypts, and the hash with the mask must equal
        the tag in all sixteen bytes, compared whole so a wrong tag says
        nothing about where it went wrong. A box that does not open is
        wiped: the counter run has already turned it into plaintext-shaped
        bytes, and unauthenticated plaintext is not something to leave in a
        buffer the caller might read.

        They were C around memory_copy, memory_zero and crypto_forget, and
        what that cost was not the calls: the zero state, the counter block,
        the lengths and the header went to memory a byte or eight bytes at a
        time just before the two routines loaded them sixteen or sixty four
        at a time, and a load that no single store can answer waits for every
        store in front of it -- the whole counter run's -- to reach the
        cache. On the 9950X ghash_blocks spent more of a seal waiting on its
        state than hashing. Here each of those blocks is one store, made as
        early as it can be; the header is never zeroed, since the run turns
        it into the header xored with the mask and the mask is that xored
        with the header again; and the hash, the mask and the tag live in a
        few words of stack that are wiped before returning. The key is
        net.c's prepared key: the 176-byte schedule, then the GHASH table at
        192.
*/
_Static_assert(offset_of(crypto_aesgcm_key, table) == 192,
               "the seal bodies find the GHASH table at 192");

fn waterlink_seal_box(crypto_aesgcm_key address_to key, p8 address_to datagram,
                      positive used, positive box);
p8 waterlink_open_box(crypto_aesgcm_key address_to key,
                        p8 address_to datagram, positive box);

#define WATERLINK_SEAL_ASM_IMPLEMENTATION
#include "seal.asm.c"

/*
        The box a datagram goes out with, for used bytes of frames: cut to
        whole blocks, as WireGuard pads -- except a box with no room left for
        another frame, which is padded to the full size. A keystroke is then
        a 48-byte datagram and not a 1200-byte one, and a run of full frames
        is still all one size, which is what segment offload needs.
*/
positive waterlink_box(positive used)
{
        if (used > WATERLINK_PAYLOAD - WATERLINK_HEADER_MOST)
                return WATERLINK_PAYLOAD;
        return used ? (used + 15) & ~(positive)15 : 16;
}

/*
        Seal a datagram whose header is written and whose box holds used
        bytes of frames, and answer its length. The rest of the box is
        zeroed first -- padding is part of what is authenticated, and a box
        that ends in leftover bytes from the last datagram would be sealing
        whatever they were.
*/
positive waterlink_seal(crypto_aesgcm_key address_to key, p8 address_to datagram,
                        positive used)
{
        positive box;

        /*      `used` is normally the result of waterlink_fill, but sealing
                is also an application-facing boundary.  Refuse an impossible
                span before padding arithmetic or the assembly receives it;
                otherwise a wrapped size can turn the padding clear into a
                write outside the datagram. */
        if (used > WATERLINK_PAYLOAD)
                return 0;
        box = waterlink_box(used);

        waterlink_seal_box(key, datagram, used, box);
        return 16 + box + 16;
}

/*
        Open a datagram of length bytes in place. The tag is checked over the
        ciphertext before anything is trusted, compared whole so a wrong tag
        says nothing about where it went wrong, and on failure the box is
        wiped: the counter run has already turned it into plaintext-shaped
        bytes, and unauthenticated plaintext is not something to leave lying
        in a buffer the caller might read.

        Returns false for a tag that does not verify, or a length that is not
        a datagram's. The counter is only trustworthy after this returns true,
        which is why the replay window is asked afterwards and never before.
*/
p8 waterlink_open(crypto_aesgcm_key address_to key, p8 address_to datagram,
                    positive length)
{
        if (length < 48 || length > WATERLINK_DATAGRAM || length % 16)
                return false;
        return waterlink_open_box(key, datagram, length - 32);
}

#endif // WATERLINK_SEAL_INCLUDED
