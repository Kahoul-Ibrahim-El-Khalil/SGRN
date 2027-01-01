import { useState } from "react";

export function useAuthForm() {
    const [form_data, setFormData] = useState({ email: "", password: "" });
    const handleChange = (t_e: React.ChangeEvent<HTMLInputElement>) => {
        const { name, value } = t_e.target;
        setFormData((t_prev) => ({ ...t_prev, [name]: value }));
    };
    return { formData: form_data, handleChange };
}
