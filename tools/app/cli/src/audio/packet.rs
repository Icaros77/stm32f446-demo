pub const SYNC_BYTE: u8 = 0xA6;

/// sync, seq, rate, count
pub const HEADER_SIZE: usize = 7;
pub const CRC_SIZE: usize = 4;

/// The most samples a packet may claim. A header that claims more is not a packet: it is
/// noise that happens to start with the sync byte, and must not make us wait for 128 KiB.
pub const MAX_SAMPLES: usize = 1024;

#[derive(Debug, Clone, Eq, PartialEq)]
pub struct AudioPacket {
    pub seq: u16,
    pub rate_hz: u16,
    pub samples: Vec<u16>,
}

/// Packets out of a stream of bytes that has no boundaries: it may start in the middle of a
/// packet, carry text between packets (the firmware writes a line of levels every second),
/// and hand over a packet in pieces.
pub struct PacketStream {
    /// What has been pushed and is not a packet yet. It always starts at a sync byte once
    /// `push` has returned, or is a part of a packet that is still arriving.
    buffer: Vec<u8>,
    discarded: usize,
    corrupted: usize,
}

impl PacketStream {
    pub fn new() -> Self {
        Self {
            buffer: Vec::new(),
            discarded: 0,
            corrupted: 0,
        }
    }

    /// Take the next chunk of bytes off the port. Returns every packet that is now whole, in
    /// order; the bytes of a packet that is not whole yet are kept for the next call.
    ///
    /// - Bytes in front of a sync byte are discarded (and counted in `discarded_bytes`).
    /// - A sync byte followed by a header that claims more than MAX_SAMPLES is not a packet:
    ///   the sync byte is discarded and the search goes on right after it.
    /// - A candidate whose crc is wrong is counted in `corrupt_packets`, its sync byte is
    ///   discarded and the search goes on right after it (NOT after the whole candidate: its
    ///   bytes may hold the start of a real packet).
    pub fn push(&mut self, bytes: &[u8]) -> Vec<AudioPacket> {
        self.buffer.extend_from_slice(bytes);

        let mut packets = Vec::new();

        // One chunk can hold several packets, noise in front of them, or a false start: look
        // at the front of the buffer until what is left cannot be a packet yet.
        loop {
            // Noise in front of the sync byte, or all of it when there is no sync byte at all
            let sync = self.buffer.iter().position(|byte| *byte == SYNC_BYTE);
            let noise = sync.unwrap_or(self.buffer.len());

            self.buffer.drain(..noise);
            self.discarded += noise;

            if self.buffer.len() < HEADER_SIZE {
                return packets;
            }

            let count = u16::from_le_bytes([self.buffer[5], self.buffer[6]]) as usize;

            if count > MAX_SAMPLES {
                // not a packet: the sync byte was only a byte of the noise
                self.buffer.remove(0);
                self.discarded += 1;
                continue;
            }

            let total = HEADER_SIZE + count * 2 + CRC_SIZE;

            if self.buffer.len() < total {
                return packets;
            }

            let (body, crc) = self.buffer[..total].split_at(total - CRC_SIZE);

            if crc32fast::hash(body) != u32::from_le_bytes([crc[0], crc[1], crc[2], crc[3]]) {
                // its bytes may hold the start of a real packet: only the sync byte goes
                self.corrupted += 1;
                self.buffer.remove(0);
                self.discarded += 1;
                continue;
            }

            packets.push(AudioPacket {
                seq: u16::from_le_bytes([body[1], body[2]]),
                rate_hz: u16::from_le_bytes([body[3], body[4]]),
                samples: body[HEADER_SIZE..]
                    .as_chunks::<2>()
                    .0
                    .iter()
                    .map(|sample| u16::from_le_bytes(*sample))
                    .collect(),
            });

            self.buffer.drain(..total);
        }
    }

    /// Bytes thrown away because they were not part of any packet
    pub fn discarded_bytes(&self) -> usize {
        self.discarded
    }

    /// Candidates that had a sync byte and a plausible header, but a wrong crc
    pub fn corrupt_packets(&self) -> usize {
        self.corrupted
    }
}

#[cfg(test)]
mod tests {

    mod helper {
        use super::super::{AudioPacket, PacketStream};

        pub const RATE: u16 = 16000;

        /// Everything the stream gives back for these chunks, in order
        pub fn pushed(stream: &mut PacketStream, chunks: &[&[u8]]) -> Vec<AudioPacket> {
            let mut packets = Vec::new();

            for chunk in chunks {
                packets.extend(stream.push(chunk));
            }

            packets
        }

        pub fn expected(seq: u16, samples: &[u16]) -> AudioPacket {
            AudioPacket {
                seq,
                rate_hz: RATE,
                samples: samples.to_vec(),
            }
        }
    }

    mod push {
        use super::helper::*;
        use crate::audio::packet::{AudioPacket, MAX_SAMPLES, PacketStream};
        use test_utils::audio;

        /// The byte of the second sample, one past the header
        const HEADER_AND_ONE: usize = 7 + 2;

        #[test]
        fn should_return_the_packet_when_one_whole_packet_is_pushed() {
            let mut stream = PacketStream::new();
            let bytes = audio::packet(1, RATE, &[0, 2048, 4095]);

            let packets = stream.push(&bytes);

            assert_eq!(packets, [expected(1, &[0, 2048, 4095])]);
        }

        #[test]
        fn should_keep_the_values_of_the_fields_when_they_use_both_bytes() {
            let mut stream = PacketStream::new();
            let bytes = audio::packet(0x1234, 0xABCD, &[0x0102, 0xFFFE]);

            let packets = stream.push(&bytes);

            let want = [AudioPacket {
                seq: 0x1234,
                rate_hz: 0xABCD,
                samples: vec![0x0102, 0xFFFE],
            }];
            assert_eq!(packets, want);
        }

        #[test]
        fn should_return_every_packet_in_order_when_several_are_pushed_at_once() {
            let mut stream = PacketStream::new();
            let mut bytes = audio::packet(7, RATE, &[1, 2]);
            bytes.extend(audio::packet(8, RATE, &[3, 4]));
            bytes.extend(audio::packet(9, RATE, &[5, 6]));

            let packets = stream.push(&bytes);

            let want = [
                expected(7, &[1, 2]),
                expected(8, &[3, 4]),
                expected(9, &[5, 6]),
            ];
            assert_eq!(packets, want);
        }

        #[test]
        fn should_return_nothing_when_the_packet_is_not_whole_yet() {
            let mut stream = PacketStream::new();
            let bytes = audio::packet(1, RATE, &[10, 20, 30]);

            let packets = stream.push(&bytes[..bytes.len() - 1]);

            assert!(packets.is_empty());
        }

        #[test]
        fn should_return_the_packet_when_the_rest_arrives_in_the_next_push() {
            let mut stream = PacketStream::new();
            let bytes = audio::packet(1, RATE, &[10, 20, 30]);
            let (first, second) = bytes.split_at(9);

            let packets = pushed(&mut stream, &[first, second]);

            assert_eq!(packets, [expected(1, &[10, 20, 30])]);
        }

        #[test]
        fn should_return_the_packet_when_it_arrives_one_byte_at_a_time() {
            let mut stream = PacketStream::new();
            let bytes = audio::packet(3, RATE, &[100, 200]);
            let chunks: Vec<&[u8]> = bytes.chunks(1).collect();

            let packets = pushed(&mut stream, &chunks);

            assert_eq!(packets, [expected(3, &[100, 200])]);
        }

        #[test]
        fn should_return_the_packet_when_the_cut_falls_inside_the_header() {
            let mut stream = PacketStream::new();
            let bytes = audio::packet(5, RATE, &[9]);
            let (first, second) = bytes.split_at(3);

            let packets = pushed(&mut stream, &[first, second]);

            assert_eq!(packets, [expected(5, &[9])]);
        }

        #[test]
        fn should_skip_the_bytes_in_front_when_the_stream_starts_in_the_middle_of_a_packet() {
            let mut stream = PacketStream::new();
            let cut = audio::packet(1, RATE, &[11, 22, 33, 44]);
            let mut bytes = cut[9..].to_vec();
            bytes.extend(audio::packet(2, RATE, &[55, 66]));

            let packets = stream.push(&bytes);

            assert_eq!(packets, [expected(2, &[55, 66])]);
        }

        #[test]
        fn should_skip_the_text_when_a_line_comes_between_two_packets() {
            let mut stream = PacketStream::new();
            let mut bytes = audio::packet(1, RATE, &[1]);
            bytes.extend(b"mic_mean=2048 mic_rms=12 mic_peak=40 blocks=62\n");
            bytes.extend(audio::packet(2, RATE, &[2]));

            let packets = stream.push(&bytes);

            assert_eq!(packets, [expected(1, &[1]), expected(2, &[2])]);
        }

        #[test]
        fn should_return_the_packet_when_the_text_comes_in_pieces_around_it() {
            let mut stream = PacketStream::new();
            let mut bytes = b"vdda=3300 po".to_vec();
            bytes.extend(audio::packet(4, RATE, &[7, 8]));
            bytes.extend(b"t=1650\n");
            let chunks: Vec<&[u8]> = bytes.chunks(5).collect();

            let packets = pushed(&mut stream, &chunks);

            assert_eq!(packets, [expected(4, &[7, 8])]);
        }

        #[test]
        fn should_not_return_the_packet_when_the_crc_is_wrong() {
            let mut stream = PacketStream::new();
            let bytes = audio::packet_with_bad_crc(1, RATE, &[1, 2, 3]);

            let packets = stream.push(&bytes);

            assert!(packets.is_empty());
        }

        #[test]
        fn should_not_return_the_packet_when_a_sample_was_damaged() {
            let mut stream = PacketStream::new();
            let mut bytes = audio::packet(1, RATE, &[1, 2, 3]);
            bytes[HEADER_AND_ONE] ^= 0x10;

            let packets = stream.push(&bytes);

            assert!(packets.is_empty());
        }

        #[test]
        fn should_return_the_next_packet_when_the_one_before_has_a_wrong_crc() {
            let mut stream = PacketStream::new();
            let mut bytes = audio::packet_with_bad_crc(1, RATE, &[1, 2, 3]);
            bytes.extend(audio::packet(2, RATE, &[4, 5, 6]));

            let packets = stream.push(&bytes);

            assert_eq!(packets, [expected(2, &[4, 5, 6])]);
        }

        #[test]
        fn should_find_the_real_packet_when_a_sync_byte_in_the_noise_promises_a_long_one() {
            // 0xA6 then a header of 100 samples: 211 bytes in all are needed to judge it, and the
            // 12 real packets (19 bytes each) are inside them
            let mut stream = PacketStream::new();
            let mut bytes = audio::header_only(0, RATE, 100);
            for seq in 1..=12 {
                bytes.extend(audio::packet(seq, RATE, &[seq; 4]));
            }

            let packets = stream.push(&bytes);

            let want: Vec<AudioPacket> = (1..=12).map(|seq| expected(seq, &[seq; 4])).collect();
            assert_eq!(packets, want);
        }

        #[test]
        fn should_not_wait_for_more_bytes_when_the_header_claims_too_many_samples() {
            let mut stream = PacketStream::new();
            let mut bytes = audio::header_only(0, RATE, (MAX_SAMPLES + 1) as u16);
            bytes.extend(audio::packet(1, RATE, &[1, 2]));

            let packets = stream.push(&bytes);

            assert_eq!(packets, [expected(1, &[1, 2])]);
        }

        #[test]
        fn should_not_wait_for_more_bytes_when_the_header_claims_65535_samples() {
            let mut stream = PacketStream::new();
            let mut bytes = audio::header_only(0, RATE, 0xFFFF);
            bytes.extend(audio::packet(1, RATE, &[1, 2]));

            let packets = stream.push(&bytes);

            assert_eq!(packets, [expected(1, &[1, 2])]);
        }

        #[test]
        fn should_return_the_packet_when_it_has_the_most_samples_there_may_be() {
            let mut stream = PacketStream::new();
            let samples: Vec<u16> = (0..MAX_SAMPLES as u16).collect();
            let bytes = audio::packet(1, RATE, &samples);

            let packets = stream.push(&bytes);

            assert_eq!(packets, [expected(1, &samples)]);
        }

        #[test]
        fn should_return_the_packet_when_a_sample_holds_the_sync_byte() {
            let mut stream = PacketStream::new();
            let bytes = audio::packet(1, RATE, &[0x00A6, 0xA600, 0xA6A6]);

            let packets = stream.push(&bytes);

            assert_eq!(packets, [expected(1, &[0x00A6, 0xA600, 0xA6A6])]);
        }

        #[test]
        fn should_return_nothing_when_nothing_is_pushed() {
            let mut stream = PacketStream::new();

            let packets = stream.push(&[]);

            assert!(packets.is_empty());
        }

        #[test]
        fn should_return_nothing_when_there_is_only_text() {
            let mut stream = PacketStream::new();

            let packets = stream.push(b"vdda=3300 pot=1650 temp=24100 temp_ds=24500\n");

            assert!(packets.is_empty());
        }
    }

    mod counts {
        use super::helper::*;
        use crate::audio::packet::PacketStream;
        use test_utils::audio;

        #[test]
        fn should_count_nothing_when_the_stream_is_only_packets() {
            let mut stream = PacketStream::new();
            let mut bytes = audio::packet(1, RATE, &[1, 2]);
            bytes.extend(audio::packet(2, RATE, &[3, 4]));

            let _ = stream.push(&bytes);

            assert_eq!(stream.discarded_bytes(), 0);
            assert_eq!(stream.corrupt_packets(), 0);
        }

        #[test]
        fn should_count_the_bytes_of_the_text_when_it_is_skipped() {
            let mut stream = PacketStream::new();
            let text = b"mic_mean=2048\n";
            let mut bytes = text.to_vec();
            bytes.extend(audio::packet(1, RATE, &[1]));

            let _ = stream.push(&bytes);

            assert_eq!(stream.discarded_bytes(), text.len());
            assert_eq!(stream.corrupt_packets(), 0);
        }

        #[test]
        fn should_not_count_the_bytes_of_a_packet_that_is_still_arriving() {
            let mut stream = PacketStream::new();
            let bytes = audio::packet(1, RATE, &[1, 2, 3]);

            let _ = stream.push(&bytes[..10]);

            assert_eq!(stream.discarded_bytes(), 0);
            assert_eq!(stream.corrupt_packets(), 0);
        }

        #[test]
        fn should_count_one_corrupt_packet_when_the_crc_is_wrong() {
            let mut stream = PacketStream::new();
            let bytes = audio::packet_with_bad_crc(1, RATE, &[1, 2, 3]);

            let _ = stream.push(&bytes);

            assert_eq!(stream.corrupt_packets(), 1);
        }

        #[test]
        fn should_count_the_bytes_of_a_corrupt_packet_as_discarded_when_the_next_one_is_found() {
            let mut stream = PacketStream::new();
            let bad = audio::packet_with_bad_crc(1, RATE, &[1, 2, 3]);
            let mut bytes = bad.clone();
            bytes.extend(audio::packet(2, RATE, &[4]));

            let _ = stream.push(&bytes);

            assert_eq!(stream.discarded_bytes(), bad.len());
            assert_eq!(stream.corrupt_packets(), 1);
        }

        #[test]
        fn should_count_the_same_when_the_bytes_arrive_one_at_a_time() {
            let mut whole = PacketStream::new();
            let mut slow = PacketStream::new();
            let mut bytes = b"text\n".to_vec();
            bytes.extend(audio::packet_with_bad_crc(1, RATE, &[1, 2]));
            bytes.extend(audio::packet(2, RATE, &[3]));
            let chunks: Vec<&[u8]> = bytes.chunks(1).collect();

            let _ = whole.push(&bytes);
            let _ = pushed(&mut slow, &chunks);

            assert_eq!(slow.discarded_bytes(), whole.discarded_bytes());
            assert_eq!(slow.corrupt_packets(), whole.corrupt_packets());
        }

        #[test]
        fn should_not_count_a_header_that_claims_too_many_samples_as_a_corrupt_packet() {
            let mut stream = PacketStream::new();
            let mut bytes = audio::header_only(0, RATE, 0xFFFF);
            bytes.extend(audio::packet(1, RATE, &[1]));

            let _ = stream.push(&bytes);

            assert_eq!(stream.corrupt_packets(), 0);
            assert_eq!(stream.discarded_bytes(), 7);
        }
    }
}
