use crate::args::Arg;
use crate::ops::boot::BootOpParser;
use crate::ops::erase::EraseOpParser;
use crate::ops::execute::Command;
use crate::ops::execute::OpExecute;
use crate::ops::finish::FinishOpParser;
use crate::ops::hello::HelloOpParser;
use crate::ops::help::HelpOpParser;
use crate::ops::record::RecordOpParser;
use crate::ops::selftest::SelftestOpParser;
use crate::ops::upload::UploadOpParser;

pub(crate) trait OpParserContract {
    type Output;

    fn command(&self) -> &str;

    fn parse(&self, args: &[Arg]) -> Option<Self::Output>;

    fn matches_cmd(&self, arg: &Arg) -> bool {
        <Arg as std::borrow::Borrow<str>>::borrow(arg) == self.command()
    }
}

#[derive(Debug)]
struct Name(String);

impl Name {
    pub fn new(name: impl Into<String>) -> Self {
        Self(name.into())
    }
}

#[derive(Debug)]
struct Value(String);

impl Value {
    pub fn new(value: impl Into<String>) -> Self {
        Self(value.into())
    }
}

#[derive(Debug)]
pub(crate) struct CommandArg {
    name: Name,
    value: Value,
}

impl CommandArg {
    pub fn new(name: impl Into<String>, value: impl Into<String>) -> Self {
        Self {
            name: Name::new(name),
            value: Value::new(value),
        }
    }

    pub fn is_name(&self, name: &str) -> bool {
        self.name.0 == name
    }

    pub fn value(&self) -> &str {
        &self.value.0
    }
}

pub enum OpFactoryResult {
    Exe(OpExecute),
    NoCommand,
    InvalidArgs { cmd: String, args: Vec<String> },
}

pub struct OpFactory {
    parsers: Vec<Box<dyn OpParserContract<Output = Command>>>,
}

impl OpFactory {
    #[inline(always)]
    fn new() -> OpFactory {
        Self {
            parsers: vec![
                Box::new(HelpOpParser),
                Box::new(HelloOpParser),
                Box::new(SelftestOpParser),
                Box::new(EraseOpParser),
                Box::new(UploadOpParser),
                Box::new(FinishOpParser),
                Box::new(BootOpParser),
                Box::new(RecordOpParser),
            ],
        }
    }

    pub fn get_cmd(cmd: &Arg, args: &[Arg]) -> OpFactoryResult {
        let instance = Self::new();

        let op_parser = instance
            .parsers
            .iter()
            .find(|parser| parser.matches_cmd(cmd));

        if let Some(op_parser) = op_parser {
            return match op_parser.parse(args) {
                Some(cmd) => OpFactoryResult::Exe(OpExecute::new(cmd)),
                None => OpFactoryResult::InvalidArgs {
                    cmd: op_parser.command().to_string(),
                    args: args.iter().map(Arg::to_string).collect(),
                },
            };
        }

        OpFactoryResult::NoCommand
    }
}
