use std::io::Write;

pub const HEADER_SIZE: usize = 44;

/// The header of a WAV file with 16 bit PCM samples, mono, followed by `data_bytes` bytes of
/// samples (little endian, two bytes each).
///
/// RIFF layout: "RIFF" | size of what follows (36 + data_bytes) | "WAVE" | "fmt " | 16 |
/// format 1 (PCM) | channels 1 | rate | bytes per second | block align 2 | bits 16 |
/// "data" | data_bytes. All numbers little endian.
pub fn header(rate_hz: u32, data_bytes: u32) -> [u8; HEADER_SIZE] {
    let mut header = [0u8; HEADER_SIZE];
    let mut cursor = &mut header[..];

    cursor.write_all(b"RIFF").unwrap();
    cursor
        .write_all((36u32 + data_bytes).to_le_bytes().as_ref())
        .unwrap();
    cursor.write_all(b"WAVE").unwrap();

    cursor.write_all(b"fmt ").unwrap();
    cursor.write_all(16u32.to_le_bytes().as_ref()).unwrap();
    cursor.write_all(1u16.to_le_bytes().as_ref()).unwrap();
    cursor.write_all(1u16.to_le_bytes().as_ref()).unwrap();
    cursor.write_all(rate_hz.to_le_bytes().as_ref()).unwrap();
    cursor
        .write_all(rate_hz.checked_mul(2).unwrap().to_le_bytes().as_ref())
        .unwrap();
    cursor.write_all(2u16.to_le_bytes().as_ref()).unwrap();
    cursor.write_all(16u16.to_le_bytes().as_ref()).unwrap();

    cursor.write_all(b"data").unwrap();
    cursor.write_all(data_bytes.to_le_bytes().as_ref()).unwrap();

    header
}

/// A sample of the ADC (0 to 4095, 2048 is the middle) as a signed 16 bit sample: the middle
/// is 0 and one step of the ADC is 16 steps of the WAV. Whatever is outside the ADC's range
/// is held at the ends of the i16 range and does not wrap.
pub fn pcm(sample: u16) -> i16 {
    let s = (sample as i32 - 2048) * 16;
    s.clamp(i16::MIN as i32, i16::MAX as i32) as i16
}

/// The whole file: the header, then the samples, two bytes each, little endian.
/// None when the samples are more than a WAV file can hold (the sizes are u32).
pub fn file_bytes(rate_hz: u16, samples: &[i16]) -> Option<Vec<u8>> {
    let data_bytes = u32::try_from(samples.len().checked_mul(2)?).ok()?;

    // the riff size is 36 more than the data, and has to fit as well
    data_bytes.checked_add(36)?;

    let mut bytes = Vec::with_capacity(HEADER_SIZE + samples.len() * 2);
    bytes.extend_from_slice(&header(u32::from(rate_hz), data_bytes));

    for sample in samples {
        bytes.extend_from_slice(&sample.to_le_bytes());
    }

    Some(bytes)
}

#[cfg(test)]
mod tests {

    mod file_bytes {
        use crate::audio::wav::{HEADER_SIZE, file_bytes, header};

        #[test]
        fn should_be_the_header_and_the_samples_when_there_are_samples() {
            let samples = [0i16, -1, 32767, -32768];

            let bytes = file_bytes(16000, &samples).unwrap();

            assert_eq!(bytes[..HEADER_SIZE], header(16000, 8));
            assert_eq!(
                bytes[HEADER_SIZE..],
                [0x00, 0x00, 0xFF, 0xFF, 0xFF, 0x7F, 0x00, 0x80]
            );
        }

        #[test]
        fn should_be_only_the_header_when_there_are_no_samples() {
            let bytes = file_bytes(16000, &[]).unwrap();

            assert_eq!(bytes, header(16000, 0));
        }
    }

    mod header {
        use crate::audio::wav::{HEADER_SIZE, header};

        #[test]
        fn should_be_44_bytes_long() {
            let bytes = header(16000, 0);

            assert_eq!(bytes.len(), HEADER_SIZE);
        }

        #[test]
        fn should_match_the_header_of_one_second_of_16_khz_mono_when_there_are_32000_bytes() {
            // 16000 samples of 2 bytes. Written out by hand from the RIFF description.
            let expected: [u8; 44] = [
                b'R', b'I', b'F', b'F', 0x24, 0x7D, 0x00, 0x00, // 36 + 32000 = 32036
                b'W', b'A', b'V', b'E', b'f', b'm', b't', b' ', 0x10, 0x00, 0x00, 0x00, // 16
                0x01, 0x00, // PCM
                0x01, 0x00, // mono
                0x80, 0x3E, 0x00, 0x00, // 16000
                0x00, 0x7D, 0x00, 0x00, // 32000 bytes per second
                0x02, 0x00, // block align
                0x10, 0x00, // 16 bits
                b'd', b'a', b't', b'a', 0x00, 0x7D, 0x00, 0x00, // 32000
            ];

            let bytes = header(16000, 32000);

            assert_eq!(bytes, expected);
        }

        #[test]
        fn should_have_a_riff_size_of_36_when_there_is_no_data() {
            let bytes = header(16000, 0);

            assert_eq!(bytes[4..8], [36, 0, 0, 0]);
            assert_eq!(bytes[40..44], [0, 0, 0, 0]);
        }

        #[test]
        fn should_follow_the_rate_when_it_is_not_16_khz() {
            let bytes = header(8000, 100);

            assert_eq!(bytes[24..28], 8000u32.to_le_bytes());
            assert_eq!(bytes[28..32], 16000u32.to_le_bytes());
        }

        #[test]
        fn should_keep_the_data_size_in_all_four_bytes_when_it_is_large() {
            let bytes = header(16000, 0x0102_0304 - 36);

            assert_eq!(bytes[4..8], 0x0102_0304u32.to_le_bytes());
            assert_eq!(bytes[40..44], (0x0102_0304u32 - 36).to_le_bytes());
        }
    }

    mod pcm {
        use crate::audio::wav::pcm;

        #[test]
        fn should_be_zero_when_the_sample_is_the_middle_of_the_range() {
            let value = pcm(2048);

            assert_eq!(value, 0);
        }

        #[test]
        fn should_be_the_lowest_when_the_sample_is_zero() {
            let value = pcm(0);

            assert_eq!(value, -32768);
        }

        #[test]
        fn should_be_the_highest_of_the_adc_when_the_sample_is_4095() {
            let value = pcm(4095);

            assert_eq!(value, 32752);
        }

        #[test]
        fn should_step_by_16_when_the_sample_goes_up_by_one() {
            let (below, above) = (pcm(2047), pcm(2049));

            assert_eq!(below, -16);
            assert_eq!(above, 16);
        }

        #[test]
        fn should_be_the_highest_of_the_range_when_the_sample_is_4096() {
            let value = pcm(4096);

            assert_eq!(value, 32767);
        }

        #[test]
        fn should_be_the_highest_of_the_range_when_the_sample_is_65535() {
            let value = pcm(65535);

            assert_eq!(value, 32767);
        }
    }
}
