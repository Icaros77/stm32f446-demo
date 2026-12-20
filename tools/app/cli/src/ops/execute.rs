use crate::ops;
use crate::ops::parser::CommandArg;
use crate::protocol::ProtocolError;

#[derive(Debug)]
pub(crate) enum OpError {
    MissingArgument {
        cmd: CommandKind,
        arg: String,
        description: String,
    },
    InvalidArgument {
        cmd: CommandKind,
        arg: String,
        description: String,
    },
    /// The conversation with the bootloader failed
    Protocol {
        cmd: CommandKind,
        error: ProtocolError,
    },
    /// The file to upload cannot be used
    File {
        cmd: CommandKind,
        path: String,
        description: String,
    },
    /// The command ran but did not get the result it wanted (self-test, unexpected reply)
    Failed {
        cmd: CommandKind,
        description: String,
    },
}

impl OpError {
    /// Exit code of the program: 2 when the port cannot be used, 1 for anything else
    pub fn exit_code(&self) -> i32 {
        match self {
            OpError::Protocol {
                error: ProtocolError::Transport(_),
                ..
            } => 2,
            _ => 1,
        }
    }
}

impl std::fmt::Display for OpError {
    fn fmt(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result {
        match self {
            OpError::MissingArgument {
                cmd,
                arg,
                description,
            } => {
                write!(
                    f,
                    "{}: missing argument '{arg}': {description}",
                    cmd.as_ref()
                )
            }
            OpError::InvalidArgument {
                cmd,
                arg,
                description,
            } => {
                write!(
                    f,
                    "{}: invalid argument '{arg}': {description}",
                    cmd.as_ref()
                )
            }
            // The protocol only knows that nothing came back. That the board has to be put into
            // its bootloader first is what this program knows about it.
            OpError::Protocol {
                cmd,
                error: error @ ProtocolError::Timeout,
            } => write!(
                f,
                "{}: {error} (is the bootloader running? hold the blue USER button while pressing reset)",
                cmd.as_ref()
            ),
            OpError::Protocol { cmd, error } => write!(f, "{}: {error}", cmd.as_ref()),
            OpError::File {
                cmd,
                path,
                description,
            } => {
                write!(f, "{}: cannot use '{path}': {description}", cmd.as_ref())
            }
            OpError::Failed { cmd, description } => write!(f, "{}: {description}", cmd.as_ref()),
        }
    }
}

#[repr(u8)]
#[derive(Debug, Copy, Clone)]
pub(crate) enum CommandKind {
    Help = 0,
    Hello = 1,
    Selftest = 2,
    Erase = 3,
    Upload = 4,
    Finish = 5,
    Boot = 6,
    Record = 7,
}

impl AsRef<str> for CommandKind {
    fn as_ref(&self) -> &str {
        match self {
            CommandKind::Help => "help",
            CommandKind::Hello => "hello",
            CommandKind::Selftest => "selftest",
            CommandKind::Erase => "erase",
            CommandKind::Upload => "upload",
            CommandKind::Finish => "finish",
            CommandKind::Boot => "boot",
            CommandKind::Record => "record",
        }
    }
}

impl From<CommandKind> for u8 {
    fn from(kind: CommandKind) -> u8 {
        kind as u8
    }
}

impl TryFrom<u8> for CommandKind {
    type Error = ();
    fn try_from(value: u8) -> Result<Self, Self::Error> {
        match value {
            0 => Ok(CommandKind::Help),
            1 => Ok(CommandKind::Hello),
            2 => Ok(CommandKind::Selftest),
            3 => Ok(CommandKind::Erase),
            4 => Ok(CommandKind::Upload),
            5 => Ok(CommandKind::Finish),
            6 => Ok(CommandKind::Boot),
            7 => Ok(CommandKind::Record),
            _ => Err(()),
        }
    }
}

pub(crate) struct Command {
    kind: CommandKind,
    args: Vec<CommandArg>,
}

impl Command {
    pub fn new(kind: CommandKind, args: Vec<CommandArg>) -> Self {
        Self { kind, args }
    }

    #[cfg(test)]
    pub fn args(&self) -> &[CommandArg] {
        &self.args
    }
}

pub struct OpExecute {
    command: Command,
}

impl OpExecute {
    pub(crate) fn new(command: Command) -> Self {
        Self { command }
    }

    /// Run the command, print the error if there is one, and give the exit code of the program
    pub fn run_and_report(self) -> i32 {
        match self.run() {
            Ok(()) => 0,
            Err(err) => {
                eprintln!("{err}");
                err.exit_code()
            }
        }
    }

    pub(crate) fn run(self) -> Result<(), OpError> {
        match self.command.kind {
            CommandKind::Help => ops::help::HelpOp::run(self.command.args),
            CommandKind::Hello => ops::hello::HelloOp::run(self.command.args),
            CommandKind::Upload => ops::upload::UploadOp::run(self.command.args),
            CommandKind::Finish => ops::finish::FinishOp::run(self.command.args),
            CommandKind::Boot => ops::boot::BootOp::run(self.command.args),
            CommandKind::Erase => ops::erase::EraseOp::run(self.command.args),
            CommandKind::Record => ops::record::RecordOp::run(self.command.args),
            CommandKind::Selftest => ops::selftest::SelftestOp::run(self.command.args),
        }
    }
}
#[cfg(test)]
mod tests {

    mod display {
        use crate::ops::execute::{CommandKind, OpError};
        use crate::protocol::{ProtocolError, Refusal};

        #[test]
        fn should_tell_how_to_enter_the_bootloader_when_the_error_is_a_timeout() {
            let error = OpError::Protocol {
                cmd: CommandKind::Hello,
                error: ProtocolError::Timeout,
            };

            let text = error.to_string();

            assert!(text.starts_with("hello: "));
            assert!(text.contains("USER button"));
        }

        #[test]
        fn should_only_name_the_command_and_the_error_when_the_error_is_not_a_timeout() {
            let error = OpError::Protocol {
                cmd: CommandKind::Boot,
                error: ProtocolError::Refused(Refusal::NotReady),
            };

            let text = error.to_string();

            assert!(text.starts_with("boot: "));
            assert!(!text.contains("USER button"));
        }
    }
}
