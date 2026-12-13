use cli::args::Cli;

fn main() {

    let args = std::env::args().collect::<Vec<String>>();

    let executable = match Cli::parse(args) {
        Ok(executable) => executable,
        Err(err) => {
            println!("An error has occurred: {}", err);
            std::process::exit(1);
        }
    };

    std::process::exit(executable.run_and_report());
}
