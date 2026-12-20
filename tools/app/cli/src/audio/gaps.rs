/// Counts the packets that never arrived, from the sequence numbers of those that did.
/// The number is a u16 and wraps: after 65535 comes 0.
#[derive(Default, Debug)]
pub struct Gaps {
    expected: Option<u16>,
}

impl Gaps {
    #[inline(always)]
    pub fn new() -> Self {
        Self::default()
    }

    /// The packet with this `seq` has arrived. Returns how many packets are missing before it.
    ///
    /// - The first one is never preceded by a loss: 0.
    /// - The one that follows the last is 0 lost, and the one after a jump of n is n lost.
    /// - A `seq` that is behind what was expected (a repeat, or one that came late) is 0 lost
    ///   and changes nothing: "behind" is when the distance forwards is 0x8000 or more.
    pub fn observe(&mut self, seq: u16) -> u16 {
        let Some(expected) = self.expected else {
            self.expected = Some(seq.wrapping_add(1));
            return 0;
        };

        let lost = seq.wrapping_sub(expected);

        if lost >= 0x8000 {
            return 0;
        }

        self.expected = Some(seq.wrapping_add(1));
        lost
    }
}

#[cfg(test)]
mod tests {
    use super::Gaps;

    mod observe {
        use super::Gaps;

        #[test]
        fn should_be_zero_when_it_is_the_first_packet() {
            let mut gaps = Gaps::new();

            let lost = gaps.observe(500);

            assert_eq!(lost, 0);
        }

        #[test]
        fn should_be_zero_when_the_first_packet_is_not_number_zero() {
            let mut gaps = Gaps::new();

            let lost = gaps.observe(40000);

            assert_eq!(lost, 0);
        }

        #[test]
        fn should_be_zero_when_the_packet_follows_the_last() {
            let mut gaps = Gaps::new();
            gaps.observe(10);

            let lost = gaps.observe(11);

            assert_eq!(lost, 0);
        }

        #[test]
        fn should_be_the_number_skipped_when_packets_are_missing() {
            let mut gaps = Gaps::new();
            gaps.observe(10);

            let lost = gaps.observe(14);

            assert_eq!(lost, 3);
        }

        #[test]
        fn should_be_one_when_a_single_packet_is_missing() {
            let mut gaps = Gaps::new();
            gaps.observe(10);

            let lost = gaps.observe(12);

            assert_eq!(lost, 1);
        }

        #[test]
        fn should_count_from_the_new_packet_when_a_loss_is_followed_by_the_next() {
            let mut gaps = Gaps::new();
            gaps.observe(10);
            gaps.observe(14);

            let lost = gaps.observe(15);

            assert_eq!(lost, 0);
        }

        #[test]
        fn should_be_zero_when_the_number_wraps_from_65535_to_0() {
            let mut gaps = Gaps::new();
            gaps.observe(65535);

            let lost = gaps.observe(0);

            assert_eq!(lost, 0);
        }

        #[test]
        fn should_be_the_number_skipped_when_packets_are_missing_across_the_wrap() {
            let mut gaps = Gaps::new();
            gaps.observe(65534);

            let lost = gaps.observe(2);

            assert_eq!(lost, 3);
        }

        #[test]
        fn should_be_zero_when_the_run_goes_on_after_the_wrap() {
            let mut gaps = Gaps::new();
            gaps.observe(65535);
            gaps.observe(0);

            let lost = gaps.observe(1);

            assert_eq!(lost, 0);
        }

        #[test]
        fn should_be_zero_when_the_same_packet_arrives_twice() {
            let mut gaps = Gaps::new();
            gaps.observe(10);
            gaps.observe(11);

            let lost = gaps.observe(11);

            assert_eq!(lost, 0);
        }

        #[test]
        fn should_be_zero_when_a_packet_comes_late() {
            let mut gaps = Gaps::new();
            gaps.observe(10);
            gaps.observe(14);

            let lost = gaps.observe(12);

            assert_eq!(lost, 0);
        }

        #[test]
        fn should_not_move_what_is_expected_when_a_packet_comes_late() {
            let mut gaps = Gaps::new();
            gaps.observe(10);
            gaps.observe(14);
            gaps.observe(12);

            let lost = gaps.observe(15);

            assert_eq!(lost, 0);
        }

        #[test]
        fn should_be_zero_when_a_packet_comes_late_across_the_wrap() {
            let mut gaps = Gaps::new();
            gaps.observe(65535);
            gaps.observe(1);

            let lost = gaps.observe(0);

            assert_eq!(lost, 0);
        }

        #[test]
        fn should_count_the_biggest_forward_jump_when_it_is_just_under_half_the_range() {
            let mut gaps = Gaps::new();
            gaps.observe(0);

            let lost = gaps.observe(0x8000);

            assert_eq!(lost, 0x7FFF);
        }

        #[test]
        fn should_be_zero_when_the_jump_is_half_the_range_or_more() {
            // the distance forwards from 1 (expected) to 0x8001 is 0x8000: behind, not 32768 lost
            let mut gaps = Gaps::new();
            gaps.observe(0);

            let lost = gaps.observe(0x8001);

            assert_eq!(lost, 0);
        }
    }
}
