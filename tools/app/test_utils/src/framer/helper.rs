//! Helpers for tests that deal with frames. They damage and cut bytes; they do not assert,
//! and they know nothing about any particular command or Op.

/// A copy of `bytes` with one bit of the byte at `index` flipped
pub fn damaged(bytes: &[u8], index: usize) -> Vec<u8> {
    let mut copy = bytes.to_vec();
    copy[index] ^= 0x01;

    copy
}

/// `noise` in front of `frame`, the way a port that had other traffic before it delivers it
pub fn preceded_by(noise: &[u8], frame: &[u8]) -> Vec<u8> {
    let mut bytes = noise.to_vec();
    bytes.extend_from_slice(frame);

    bytes
}

#[cfg(test)]
mod tests {

    mod damaged {
        use crate::framer::helper::damaged;

        #[test]
        fn should_change_only_the_byte_at_the_index() {
            let original = [1u8, 2, 3];

            let copy = damaged(&original, 1);

            assert_eq!(copy, vec![1, 3, 3]);
            assert_eq!(original, [1, 2, 3]);
        }
    }

    mod preceded_by {
        use crate::framer::helper::preceded_by;

        #[test]
        fn should_put_the_noise_in_front_of_the_frame() {
            let bytes = preceded_by(&[0x00, 0x13], &[0xA5, 0x01]);

            assert_eq!(bytes, vec![0x00, 0x13, 0xA5, 0x01]);
        }
    }
}
