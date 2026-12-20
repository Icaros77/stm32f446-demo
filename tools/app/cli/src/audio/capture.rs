use crate::audio::{Gaps, PacketStream, wav};
use crate::transport::{Transport, TransportError};

/// Bytes asked of the port at a time: about 3 packets of 256 samples
const CHUNK_SIZE: usize = 2048;

/// What a recording came to
#[derive(Debug, Eq, PartialEq)]
pub struct Capture {
    pub rate_hz: u16,
    /// Exactly `seconds * rate_hz` samples, silence in place of the packets that were lost
    pub samples: Vec<i16>,
    pub packets: usize,
    pub lost_packets: usize,
    pub corrupt_packets: usize,
    pub discarded_bytes: usize,
}

#[derive(Debug, Eq, PartialEq)]
pub enum CaptureError {
    /// Nothing arrived within the port's timeout
    Silent,
    /// The port reads nothing and does not time out: it is gone
    Closed,
    Port(String),
    /// A packet announces another rate than the first one did: the stream is not one recording
    RateChanged {
        first: u16,
        now: u16,
    },
}

impl From<TransportError> for CaptureError {
    fn from(error: TransportError) -> CaptureError {
        match error {
            TransportError::Timeout => CaptureError::Silent,
            TransportError::Peripheral(description) => CaptureError::Port(description),
        }
    }
}

impl std::fmt::Display for CaptureError {
    fn fmt(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result {
        match self {
            CaptureError::Silent => write!(
                f,
                "no audio arrived within the timeout (is the app running and the baud rate the firmware's?)"
            ),
            CaptureError::Closed => write!(f, "the port stopped giving bytes"),
            CaptureError::Port(description) => write!(f, "serial port error: {description}"),
            CaptureError::RateChanged { first, now } => write!(
                f,
                "the sample rate changed in the middle of the stream, from {first} Hz to {now} Hz"
            ),
        }
    }
}

/// Read audio packets off the transport until there are `seconds` of sound. The length of the
/// recording is counted in samples (of the rate the first packet announces), not by the clock:
/// a packet that was lost is silence in its place, so the file is as long as the sound was.
pub fn capture(transport: &dyn Transport, seconds: u32) -> Result<Capture, CaptureError> {
    // what the port had buffered before we started is not part of the recording
    transport.clear_input()?;

    let mut stream = PacketStream::new();
    let mut gaps = Gaps::new();
    let mut chunk = [0u8; CHUNK_SIZE];

    let mut rate_hz = None;
    let mut target = usize::MAX;
    let mut samples: Vec<i16> = Vec::new();
    let mut packets = 0;
    let mut lost_packets = 0;

    while samples.len() < target {
        let read = transport.read(&mut chunk)?;

        if read == 0 {
            return Err(CaptureError::Closed);
        }

        for packet in stream.push(&chunk[..read]) {
            let first = *rate_hz.get_or_insert(packet.rate_hz);

            if packet.rate_hz != first {
                return Err(CaptureError::RateChanged {
                    first,
                    now: packet.rate_hz,
                });
            }

            target = seconds as usize * first as usize;
            packets += 1;

            // the lost packets were as long as this one: their place is silence
            let lost = gaps.observe(packet.seq) as usize;
            lost_packets += lost;
            let silence = (lost * packet.samples.len()).min(target.saturating_sub(samples.len()));
            samples.resize(samples.len() + silence, wav::pcm(2048));

            samples.extend(packet.samples.iter().map(|sample| wav::pcm(*sample)));
            samples.truncate(target);

            if samples.len() >= target {
                break;
            }
        }
    }

    Ok(Capture {
        rate_hz: rate_hz.unwrap_or_default(),
        samples,
        packets,
        lost_packets,
        corrupt_packets: stream.corrupt_packets(),
        discarded_bytes: stream.discarded_bytes(),
    })
}

#[cfg(test)]
mod tests {

    mod helper {
        use test_utils::audio;

        pub const RATE: u16 = 100;

        /// `count` packets of 4 samples, numbered from `first`; every sample of a packet is its number
        pub fn packets(first: u16, count: u16) -> Vec<u8> {
            (first..first + count)
                .flat_map(|seq| audio::packet(seq, RATE, &[2048 + seq; 4]))
                .collect()
        }
    }

    mod capture {
        use super::helper::*;
        use crate::audio::capture::{CaptureError, capture};
        use test_utils::audio;
        use test_utils::transport::helper::with_arriving;
        use test_utils::transport::mocks::{LocalTransport, MockTransport};

        #[test]
        fn should_stop_at_the_length_asked_when_there_is_more_sound_than_that() {
            // 1 second at 100 Hz is 100 samples: 25 packets of 4. 40 are sent.
            let transport = with_arriving(&packets(0, 40));

            let result = capture(&transport, 1).unwrap();

            assert_eq!(result.samples.len(), 100);
            assert_eq!(result.packets, 25);
        }

        #[test]
        fn should_cut_the_last_packet_when_the_length_ends_inside_it() {
            // 4 samples a packet and 1 second at 100 Hz: 25 packets exactly, so 2 seconds at 30
            // samples would not do. Use a rate that does not divide: 10 Hz, 1 s = 10 samples
            let bytes: Vec<u8> = (0..10)
                .flat_map(|seq| audio::packet(seq, 10, &[2048; 4]))
                .collect();
            let transport = with_arriving(&bytes);

            let result = capture(&transport, 1).unwrap();

            assert_eq!(result.samples.len(), 10);
            assert_eq!(result.packets, 3);
        }

        #[test]
        fn should_convert_the_samples_to_signed_pcm_when_they_are_adc_values() {
            let mut bytes = audio::packet(0, RATE, &[0, 2048, 4095, 2049]);
            bytes.extend(packets(1, 24));
            let transport = with_arriving(&bytes);

            let result = capture(&transport, 1).unwrap();

            assert_eq!(result.samples[..4], [-32768, 0, 32752, 16]);
        }

        #[test]
        fn should_report_the_rate_of_the_packets() {
            let transport = with_arriving(&packets(0, 25));

            let result = capture(&transport, 1).unwrap();

            assert_eq!(result.rate_hz, RATE);
        }

        #[test]
        fn should_fill_silence_when_packets_are_missing() {
            // packets 0, 1, then 4, 5...: 2 and 3 are lost, 8 samples of silence in their place
            let mut bytes = packets(0, 2);
            bytes.extend(packets(4, 40));
            let transport = with_arriving(&bytes);

            let result = capture(&transport, 1).unwrap();

            assert_eq!(result.samples.len(), 100);
            assert_eq!(result.lost_packets, 2);
            assert_eq!(result.samples[8..16], [0; 8]);
            // the packet after the hole is where it belongs: sample 16 is packet 4's
            assert_eq!(result.samples[16], (2048 + 4 - 2048) * 16);
        }

        #[test]
        fn should_not_fill_more_than_the_length_asked_when_the_loss_is_huge() {
            let mut bytes = packets(0, 1);
            bytes.extend(packets(30000, 1));
            let transport = with_arriving(&bytes);

            let result = capture(&transport, 1).unwrap();

            assert_eq!(result.samples.len(), 100);
        }

        #[test]
        fn should_count_the_damaged_and_the_stray_bytes_when_the_stream_has_them() {
            let mut bytes = b"mic_mean=2048\n".to_vec();
            bytes.extend(audio::packet_with_bad_crc(0, RATE, &[1, 2, 3, 4]));
            bytes.extend(packets(1, 30));
            let transport = with_arriving(&bytes);

            let result = capture(&transport, 1).unwrap();

            assert_eq!(result.corrupt_packets, 1);
            assert!(result.discarded_bytes >= 13);
        }

        #[test]
        fn should_forget_the_bytes_that_were_waiting_when_the_recording_starts() {
            // a packet of the stream before: its samples must not be in the recording
            let transport = with_arriving(&packets(0, 30));
            transport.stale(&audio::packet(99, RATE, &[4095; 4]));

            let result = capture(&transport, 1).unwrap();

            assert_eq!(result.packets, 25);
            assert!(!result.samples.contains(&32752));
        }

        #[test]
        fn should_fail_with_closed_when_the_port_reads_nothing_and_does_not_time_out() {
            let mut transport = MockTransport::new();
            transport.expect_clear_input().returning(|| Ok(()));
            transport.expect_read().returning(|_| Ok(0));

            let result = capture(&transport, 1);

            assert_eq!(result, Err(CaptureError::Closed));
        }

        #[test]
        fn should_fail_with_silent_when_nothing_arrives() {
            let transport = LocalTransport::silent();

            let result = capture(&transport, 1);

            assert_eq!(result, Err(CaptureError::Silent));
        }

        #[test]
        fn should_fail_with_silent_when_the_sound_stops_before_the_length_is_reached() {
            let transport = with_arriving(&packets(0, 10));

            let result = capture(&transport, 1);

            assert_eq!(result, Err(CaptureError::Silent));
        }

        #[test]
        fn should_fail_with_the_port_error_when_the_port_is_gone() {
            let transport = LocalTransport::broken("unplugged");

            let result = capture(&transport, 1);

            assert!(matches!(result, Err(CaptureError::Port(text)) if text.contains("unplugged")));
        }

        #[test]
        fn should_fail_when_a_packet_announces_another_rate() {
            let mut bytes = packets(0, 2);
            bytes.extend(audio::packet(2, RATE * 2, &[1, 2, 3, 4]));
            let transport = with_arriving(&bytes);

            let result = capture(&transport, 1);

            assert_eq!(
                result,
                Err(CaptureError::RateChanged {
                    first: RATE,
                    now: RATE * 2
                })
            );
        }

        #[test]
        fn should_be_empty_when_zero_seconds_are_asked() {
            let transport = with_arriving(&packets(0, 5));

            let result = capture(&transport, 0);

            // nothing is read and nothing is recorded; the rate is not known yet
            assert_eq!(result.unwrap().samples.len(), 0);
        }
    }
}
